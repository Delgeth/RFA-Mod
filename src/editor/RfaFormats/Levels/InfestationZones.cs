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
    public static readonly uint WeaponClass = NameHashes.ClassHash("weapon");
    public static readonly uint SquadSpawnClass = NameHashes.ClassHash("object_squad_spawn_node");
    public static readonly uint LeapNodeClass = NameHashes.ClassHash("object_leap_node");
    public static readonly uint NavpointClass = NameHashes.ClassHash("navpoint");
    public const string ObjectiveType = "Infestation objective";
    public const string WeaponSpawnType = "Infestation weapon spawn";
    /// <summary>The most tentacles a level can have (the game's: "Too many tentacles placed on level").</summary>
    public const int MostTentacles = 32;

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
    public static List<string> Apply(ZoneFile zone, InfestationSetup setup, byte[] buffer, IEnumerable<uint> taken,
                                     Func<ZoneObject, ZoneObject, bool>? stick = null)
    {
        stick ??= (marker, building) => StickToBuilding(marker, building);
        if (setup.Problem() is { } problem) throw new InvalidDataException(problem);
        var said = new List<string>();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        ZoneObject Find(uint handle, string what) =>
            byHandle.TryGetValue(handle, out ZoneObject? o) ? o : throw new InvalidDataException($"{what} {handle:X8} isn't in the zone any more");

        int repairs = 0, flagged = 0, stuck = 0;
        foreach (InfestationRound round in setup.Rounds)
        {
            foreach (InfestationObjective objective in round.Objectives)
            {
                ZoneObject marker = Find(objective.Marker, "the objective marker");
                if (!IsObjectiveMarker(marker)) throw new InvalidDataException($"{marker.Handle:X8} isn't an \"{ObjectiveType}\" marker");
                if ((marker.Flags & 1) == 0) { marker.Flags |= 1; flagged++; }
                if (setup.IsDefend || setup.IsExtermination)
                {
                    ZoneObject building = Find(objective.Building, "the building");
                    if (building.ClassHash != RfgMoverClass) throw new InvalidDataException($"the building {building.Handle:X8} isn't an rfg_mover");
                    if (setup.IsDefend)
                    {
                        if (stick(marker, building)) stuck++;
                        byte[] cap = BitConverter.GetBytes(objective.RepairCap);
                        if (marker.Property("max_repair_pct") is { } have) { if (!have.Value.AsSpan().SequenceEqual(cap)) { have.SetValue(cap); repairs++; } }
                        else { marker.AddProperty(ZoneProperty.ValueType, NameHashes.PropertyHash("max_repair_pct"), cap); repairs++; }
                    }
                    else if (setup.IsExtermination)
                    {
                        // Extermination: stick the marker on the hive so players can see what to destroy.
                        if (stick(marker, building)) stuck++;
                    }
                }
            }
            foreach (uint troop in round.SpecialTroops)
                if (SpecialTroopKind(Find(troop, "the special enemy")) == null)
                    throw new InvalidDataException($"{troop:X8} isn't a monolith or a tentacle");
        }
        if (flagged > 0) said.Add($"{flagged} objective marker(s) made persistent");
        if (repairs > 0) said.Add($"{repairs} repair limit(s) set");
        if (stuck > 0) said.Add($"{stuck} objective marker(s) put on their buildings");

        ZoneObject owner = Find(setup.FirstMarker, "the objective marker");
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
    /// Where the game's Defend maps have an objective marker: in its building, in the middle across, a metre above the
    /// floor (mp_inf01: str_ice_colonist_a's marker 0.1 m off its middle, 1.0 m above the ground; the objective's icon
    /// and health meter are drawn there). The building's box is its model's (<paramref name="triangles"/>, where the zone
    /// puts it) if known, else the zone's; the floor is the ground there (<paramref name="groundAt"/>: x, z -> height) if
    /// that is higher than the model's bottom (a building's foundations go below the ground), else the bottom.
    /// </summary>
    public static Vector3 MarkerPlaceIn(ZoneObject building, IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)>? triangles = null,
                                        Func<float, float, float?>? groundAt = null)
    {
        (Vector3 min, Vector3 max) = triangles is { Count: > 0 } ? BoxOf(triangles) : (building.BoundsMin, building.BoundsMax);
        float x = (min.X + max.X) / 2, z = (min.Z + max.Z) / 2;
        float floor = min.Y;
        if (groundAt?.Invoke(x, z) is float ground && ground > floor && ground < max.Y) floor = ground;
        return new Vector3(x, MathF.Min(floor + 1, max.Y), z);
    }

    /// <summary>The box round triangles.</summary>
    public static (Vector3 Min, Vector3 Max) BoxOf(IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)> triangles)
    {
        var min = new Vector3(float.MaxValue);
        var max = new Vector3(float.MinValue);
        foreach (var (a, b, c) in triangles)
        {
            min = Vector3.Min(min, Vector3.Min(a, Vector3.Min(b, c)));
            max = Vector3.Max(max, Vector3.Max(a, Vector3.Max(b, c)));
        }
        return (min, max);
    }

    /// <summary>Puts an objective marker where <see cref="MarkerPlaceIn"/> says for its building (its player starts stay where they are); false if it was there.</summary>
    public static bool StickToBuilding(ZoneObject marker, ZoneObject building, IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)>? triangles = null,
                                       Func<float, float, float?>? groundAt = null)
    {
        Vector3 place = MarkerPlaceIn(building, triangles, groundAt);
        if (Vector3.Distance(place, marker.Placement.Position) < 0.05f) return false;
        marker.MoveTo(place);
        return true;
    }

    /// <summary>How far a marker is from its building's box (0: in it).</summary>
    public static float DistanceToBox(Vector3 at, ZoneObject building)
    {
        Vector3 min = building.BoundsMin, max = building.BoundsMax;
        var outside = new Vector3(MathF.Max(MathF.Max(min.X - at.X, 0), at.X - max.X),
                                  MathF.Max(MathF.Max(min.Y - at.Y, 0), at.Y - max.Y),
                                  MathF.Max(MathF.Max(min.Z - at.Z, 0), at.Z - max.Z));
        return outside.Length();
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

    // ---- Weapon spawns ---------------------------------------------------------------------------------------------------

    /// <summary>
    /// An "Infestation weapon spawn" marker (type 10): the weapons hanging from it, each of a different multiplayer tier
    /// (weapons.xtbl mp_tier), are what players find there, a tier at a time as the waves' Weapon_tier goes up (checked
    /// by the game at the match's start, 0xA2A1A0: "has multiple weapons with the same tier"). No map of the game's has one.
    /// </summary>
    public static bool IsWeaponSpawn(ZoneObject o) =>
        o.ClassHash == MarkerClass && o.Property("marker_type")?.Text.Equals(WeaponSpawnType, StringComparison.OrdinalIgnoreCase) == true;

    public static List<ZoneObject> WeaponsOf(ZoneFile zone, ZoneObject spawn) =>
        zone.Objects.Where(o => o.ClassHash == WeaponClass && o.Parent == spawn.Handle).ToList();

    /// <summary>A new weapon spawn where <paramref name="at"/> is (a copy of one of the zone's markers), or null if it has none to copy.</summary>
    public static ZoneObject? AddWeaponSpawn(ZoneFile zone, Vector3 at, IEnumerable<uint> taken)
    {
        ZoneObject? like = zone.Objects.FirstOrDefault(IsWeaponSpawn) ?? zone.Objects.FirstOrDefault(o => o.ClassHash == MarkerClass);
        if (like == null) return null;
        ZoneObject spawn = ZoneFile.Copy(like, zone.NewLevelHandle(MarkerClass, taken));
        spawn.Property("marker_type")?.SetText(WeaponSpawnType);
        spawn.Flags = 0;
        zone.Insert(zone.Objects.Count, spawn);
        spawn.MoveTo(at);
        return spawn;
    }

    /// <summary>A weapon (of a weapons.xtbl name) on a weapon spawn, as the game's placed weapons are: respawns, preplaced.</summary>
    public static ZoneObject AddWeapon(ZoneFile zone, ZoneObject spawn, string weaponType, IEnumerable<uint> taken)
    {
        Vector3 at = spawn.Placement.Position + new Vector3(0, 0.5f, 0);
        ZoneObject weapon = zone.AddNew(WeaponClass,
            [Op(at, Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ),
             Text("weapon_type", weaponType), Flag("respawns", true), Flag("preplaced", true)],
            at - new Vector3(0.5f), at + new Vector3(0.5f), taken);
        zone.Attach(weapon, spawn);
        return weapon;
    }

    // ---- Enemy spawn points and leap nodes ----------------------------------------------------------------------------

    /// <summary>
    /// <paramref name="count"/> enemy spawn points (object_squad_spawn_node) on a ring round <paramref name="middle"/>,
    /// each put where <paramref name="place"/> says (on the ground, or the nav mesh): copies of one of the zone's, else
    /// as the game's Infestation maps have them (Creeper, Immediate Attack: the waves choose who comes).
    /// </summary>
    public static List<ZoneObject> AddSpawnRing(ZoneFile zone, Vector3 middle, float radius, int count, Func<Vector3, Vector3> place, IEnumerable<uint> taken)
    {
        var made = new List<ZoneObject>();
        var used = taken.ToHashSet();
        ZoneObject? like = zone.Objects.FirstOrDefault(o => o.ClassHash == SquadSpawnClass);
        for (int i = 0; i < count; i++)
        {
            float angle = MathF.Tau * i / count;
            Vector3 at = place(middle + new Vector3(MathF.Cos(angle) * radius, 0, MathF.Sin(angle) * radius));
            ZoneObject node;
            if (like != null)
            {
                node = ZoneFile.Copy(like, zone.NewLevelHandle(SquadSpawnClass, used));
                node.Flags = like.Flags;
                zone.Insert(zone.Objects.Count, node);
                node.MoveTo(at);
            }
            else
            {
                Vector3 facing = Vector3.Normalize(new Vector3(middle.X - at.X, 0, middle.Z - at.Z) + new Vector3(1e-4f, 0, 0));
                node = zone.AddNew(SquadSpawnClass,
                    [Op(at, Vector3.Cross(Vector3.UnitY, facing), Vector3.UnitY, facing),
                     Text("squad_def", "Creeper"), Text("special_anim_state", "Default"), Flag("prefer_leap_combat", false),
                     Flag("spawn_on_leap_node", false), Flag("scripted_weapon_equip", false), new NewProperty(ZoneProperty.TextType, 0xF908EAA2, Latin("None")),
                     new NewProperty(ZoneProperty.ValueType, NameHashes.PropertyHash("spawn_prob"), BitConverter.GetBytes(0f)), Flag("no_reassignment", false),
                     Text("exo_type", "rf_exo"), Flag("squad_vehicle", false), Text("vehicle_type", "Default Guerilla"), Flag("force_player_knowledge", false),
                     Flag("squad_exo", false), new NewProperty(ZoneProperty.TextType, 0x7808F62A, Latin("civ_stand_greet_b")),
                     Text("default_orders", "Immediate Attack"), Text("leash_distance", "None")],
                    at - new Vector3(0.5f), at + new Vector3(0.5f), used);
            }
            used.Add(node.Handle);
            made.Add(node);
        }
        return made;
    }

    /// <summary>
    /// Leap nodes on buildings' walls (object_leap_node "Wall", attached to the building, as the game's maps have them where
    /// creepers jump to and climb), on the building's model itself: from each of the four sides of the model's box
    /// (<paramref name="trianglesOf"/>: its triangles where the zone puts it), about every 4 m across and every 3 m up from
    /// 2 m, a line is cast in towards the building; where it meets a wall of it (steeper than about 50°) a node goes 0.15 m
    /// out from the wall, turned out from it (its second row the wall's outward direction, level; its third straight down).
    /// Nodes closer than 2 m to another are left out. A building that has leap nodes already, has no model, or is lower
    /// than 3 m, gets none. At most <paramref name="most"/> in all.
    /// </summary>
    public static List<ZoneObject> AddLeapNodes(ZoneFile zone, IEnumerable<ZoneObject> buildings, int most, IEnumerable<uint> taken,
                                                Func<ZoneObject, IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)>> trianglesOf)
    {
        var made = new List<ZoneObject>();
        var used = taken.ToHashSet();
        var withNodes = zone.Objects.Where(o => o.ClassHash == LeapNodeClass).Select(o => o.Parent).ToHashSet();
        foreach (ZoneObject building in buildings)
        {
            if (withNodes.Contains(building.Handle)) continue;
            IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)> triangles = trianglesOf(building);
            if (triangles.Count == 0) continue;
            (Vector3 min, Vector3 max) = BoxOf(triangles);
            if (max.Y - min.Y < 3) continue;
            var placed = new List<Vector3>();
            var sides = new (Vector3 Normal, Vector3 Along, float Width, Vector3 Start)[]
            {
                (Vector3.UnitX, Vector3.UnitZ, max.Z - min.Z, new Vector3(max.X, 0, min.Z)),
                (-Vector3.UnitX, Vector3.UnitZ, max.Z - min.Z, new Vector3(min.X, 0, min.Z)),
                (Vector3.UnitZ, Vector3.UnitX, max.X - min.X, new Vector3(min.X, 0, max.Z)),
                (-Vector3.UnitZ, Vector3.UnitX, max.X - min.X, new Vector3(min.X, 0, min.Z)),
            };
            float depth = MathF.Max(max.X - min.X, max.Z - min.Z) + 4;
            foreach (var (side, along, width, start) in sides)
            {
                int across = Math.Max(1, (int)(width / 4));
                for (int a = 0; a < across; a++)
                    for (float y = min.Y + 2; y <= max.Y - 1; y += 3)
                    {
                        if (made.Count >= most) return made;
                        Vector3 from = start + along * (width * (a + 0.5f) / across) + side * 2;
                        from.Y = y;
                        if (FirstHit(triangles, from, -side, depth) is not { } hit) continue;
                        Vector3 wall = new(hit.Normal.X, 0, hit.Normal.Z);
                        if (wall.Length() < 0.75f) continue;  // (a floor or a roof, not a wall)
                        wall = Vector3.Normalize(wall);
                        Vector3 at = hit.Point + wall * 0.15f;
                        if (placed.Any(p => Vector3.DistanceSquared(p, at) < 4)) continue;
                        var right = new Vector3(wall.Z, 0, -wall.X);
                        ZoneObject node = zone.AddNew(LeapNodeClass,
                            [Op(at, right, wall, -Vector3.UnitY), Text("leap_node_type", "Wall"), Flag("scripted_leap", false)],
                            at - new Vector3(0.5f), at + new Vector3(0.5f), used);
                        zone.Attach(node, building);
                        used.Add(node.Handle);
                        placed.Add(at);
                        made.Add(node);
                    }
            }
        }
        return made;
    }

    /// <summary>The leap nodes attached to buildings (those <see cref="AddLeapNodes"/> makes; the game's maps' too).</summary>
    public static List<ZoneObject> LeapNodesOnBuildings(ZoneFile zone)
    {
        var buildings = zone.Objects.Where(IsBuilding).Select(o => o.Handle).ToHashSet();
        return zone.Objects.Where(o => o.ClassHash == LeapNodeClass && buildings.Contains(o.Parent)).ToList();
    }

    /// <summary>
    /// The nearest triangle a line from <paramref name="from"/> along <paramref name="direction"/> (a unit vector) meets
    /// within <paramref name="most"/> m: where, and the triangle's normal turned back towards the line's start.
    /// </summary>
    public static (Vector3 Point, Vector3 Normal)? FirstHit(IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)> triangles, Vector3 from, Vector3 direction, float most)
    {
        float best = most;
        (Vector3 Point, Vector3 Normal)? hit = null;
        foreach (var (a, b, c) in triangles)
        {
            // Moller-Trumbore, both faces.
            Vector3 e1 = b - a, e2 = c - a;
            Vector3 p = Vector3.Cross(direction, e2);
            float det = Vector3.Dot(e1, p);
            if (MathF.Abs(det) < 1e-8f) continue;
            float inv = 1 / det;
            Vector3 s = from - a;
            float u = Vector3.Dot(s, p) * inv;
            if (u < 0 || u > 1) continue;
            Vector3 q = Vector3.Cross(s, e1);
            float v = Vector3.Dot(direction, q) * inv;
            if (v < 0 || u + v > 1) continue;
            float t = Vector3.Dot(e2, q) * inv;
            if (t <= 0 || t >= best) continue;
            Vector3 normal = Vector3.Cross(e1, e2);
            if (normal.LengthSquared() < 1e-12f) continue;
            normal = Vector3.Normalize(normal);
            if (Vector3.Dot(normal, direction) > 0) normal = -normal;
            best = t;
            hit = (from + direction * t, normal);
        }
        return hit;
    }

    static NewProperty Op(Vector3 at, Vector3 row0, Vector3 row1, Vector3 row2)
    {
        float[] op = [at.X, at.Y, at.Z, row0.X, row0.Y, row0.Z, row1.X, row1.Y, row1.Z, row2.X, row2.Y, row2.Z];
        return new NewProperty(ZoneProperty.ValueType, NameHashes.PropertyHash("op"), op.SelectMany(BitConverter.GetBytes).ToArray());
    }

    static NewProperty Text(string name, string text) => new(ZoneProperty.TextType, NameHashes.PropertyHash(name), Latin(text));
    static NewProperty Flag(string name, bool on) => new(ZoneProperty.ValueType, NameHashes.PropertyHash(name), [(byte)(on ? 1 : 0)]);
    static byte[] Latin(string text) => [.. Encoding.Latin1.GetBytes(text), 0];

    // ---- Checks -------------------------------------------------------------------------------------------------------

    /// <summary>
    /// What would break the level or make it play badly, a line each ("!" first: the game will complain or the match
    /// won't work; else advice). <paramref name="navNearest"/>: the nearest point of the nav mesh and how far (null: the
    /// level has none).
    /// </summary>
    public static List<string> Check(ZoneFile zone, InfestationSetup setup, Func<Vector3, (Vector3 Point, float Distance)?> navNearest, ISet<string>? weaponNames = null)
    {
        var said = new List<string>();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        if (setup.Problem() is { } problem) said.Add("! " + problem);
        string Which(int i) => setup.IsDefend ? $"round {i + 1}" : setup.IsExtermination ? $"wave {i + 1}" : $"area {i + 1}";

        // Scripts of monoliths and tentacles (and any other) naming objects the level hasn't: a copy made before the
        // editor renamed every handle in a script still names the game's level's objects, and a monolith's never rises.
        uint scriptHash = NameHashes.PropertyHash("logic_handler_buffer"), handlerClass = NameHashes.ClassHash("object_logic_handler");
        foreach (ZoneObject handler in zone.Objects.Where(o => o.ClassHash == handlerClass))
        {
            if (handler.Property(scriptHash) is not { } buffer || LogicScript.Read(buffer.Value) is not { } script) continue;
            var missing = script.Variables.Concat(script.ReferringValues())
                .Where(v => v.NamesObject && !v.Player && !v.Owner && v.Handle != ZoneObject.None && !byHandle.ContainsKey(v.Handle))
                .Select(v => v.Handle).Distinct().ToList();
            if (missing.Count == 0) continue;
            bool special = byHandle.TryGetValue(handler.Parent, out ZoneObject? owner) && owner.ClassHash == AnimRigClass;
            said.Add($"{(special ? "! " : "")}the script {handler.Handle:X8}{(special ? " (a monolith's or tentacle's)" : "")} names {missing.Count} object(s) the level hasn't " +
                     $"({string.Join(", ", missing.Take(4).Select(h => h.ToString("X8")))}){(special ? ": delete its set and add it again" : " (maybe in another zone)")}");
        }

        // Objectives, their starts, their buildings.
        for (int i = 0; i < setup.Rounds.Count; i++)
            foreach (InfestationObjective o in setup.Rounds[i].Objectives)
            {
                if (!byHandle.TryGetValue(o.Marker, out ZoneObject? marker)) { said.Add($"! {Which(i)}: its marker {o.Marker:X8} isn't in the level"); continue; }
                if (!IsObjectiveMarker(marker)) said.Add($"! {Which(i)}: {o.Marker:X8} isn't an \"{ObjectiveType}\" marker");
                int starts = StartsOf(zone, marker).Count;
                if (starts == 0) said.Add($"! {Which(i)}: no player starts hang from its marker {o.Marker:X8} (players start and come back there): Add 4 player starts");
                else if (starts < 4) said.Add($"{Which(i)}: only {starts} player start(s) at {o.Marker:X8}, for up to four players");
                if (setup.IsDefend || setup.IsExtermination)
                {
                    if (!byHandle.TryGetValue(o.Building, out ZoneObject? building)) said.Add($"! {Which(i)}: its hive {o.Building:X8} isn't in the level");
                    else if (!IsBuilding(building)) said.Add($"! {Which(i)}: {o.Building:X8} isn't a building that can be destroyed (an rfg_mover with a model)");
                    else if ((setup.IsDefend || setup.IsExtermination) && DistanceToBox(marker.Placement.Position, building) > 1)
                        said.Add($"{Which(i)}: its marker {o.Marker:X8} is {DistanceToBox(marker.Placement.Position, building):0} m from its building {o.Building:X8} (Build puts it on the building)");
                }
            }
        foreach (ZoneObject start in zone.Objects.Where(o => o.ClassHash == PlayerStartClass && (o.Flags & 1) != 0 && !byHandle.ContainsKey(o.Parent)))
            said.Add($"player start {start.Handle:X8} hangs from no objective: players only start at the current objective's");

        // Special enemies.
        var inRounds = setup.Rounds.SelectMany(r => r.SpecialTroops).ToHashSet();
        var tentacles = zone.Objects.Where(o => SpecialTroopKind(o) == "Tentacle").ToList();
        if (tentacles.Count > MostTentacles) said.Add($"! {tentacles.Count} tentacles: the game takes at most {MostTentacles}");
        foreach (ZoneObject t in tentacles)
            if (!byHandle.TryGetValue(t.Parent, out ZoneObject? rig) || rig.ClassHash != AnimRigClass)
                said.Add($"! tentacle {t.Handle:X8} doesn't hang from an animated rig (the game drops it)");
        foreach (ZoneObject troop in zone.Objects.Where(o => SpecialTroopKind(o) != null && !inRounds.Contains(o.Handle)))
            said.Add($"{SpecialTroopKind(troop)} {troop.Handle:X8} is in no {(setup.IsDefend ? "round" : setup.IsExtermination ? "wave" : "area")}: it never comes alive");

        // Enemies' ways about.
        bool hasNav = navNearest(Vector3.Zero) != null;
        if (!hasNav) said.Add("! the level has no nav mesh: enemies can't find their way (make one with the NavMesh tool, N)");
        int spawns = zone.Objects.Count(o => o.ClassHash == SquadSpawnClass);
        if (spawns < 16) said.Add($"only {spawns} enemy spawn point(s) (the game's maps: 66 to 136): Add enemy spawn points");
        if (!zone.Objects.Any(o => o.ClassHash == LeapNodeClass)) said.Add("no leap nodes: creepers can't jump onto walls (Put leap nodes on buildings)");
        if (hasNav)
        {
            int off = 0;
            var offNames = new List<string>();
            foreach (ZoneObject o in zone.Objects.Where(o => o.ClassHash == NavpointClass || o.ClassHash == SquadSpawnClass || o.ClassHash == PlayerStartClass))
                if (navNearest(o.Placement.Position) is { } near && near.Distance > 3)
                {
                    off++;
                    if (offNames.Count < 6) offNames.Add($"{o.Handle:X8} ({near.Distance:0} m)");
                }
            if (off > 0) said.Add($"{off} navpoint(s), spawn point(s) or player start(s) off the nav mesh: {string.Join(", ", offNames)}{(off > offNames.Count ? ", ..." : "")}");
        }

        // Weapon spawns.
        foreach (ZoneObject spawn in zone.Objects.Where(IsWeaponSpawn))
        {
            List<ZoneObject> weapons = WeaponsOf(zone, spawn);
            if (weapons.Count == 0) said.Add($"weapon spawn {spawn.Handle:X8} has no weapons");
            foreach (ZoneObject w in weapons)
                if (weaponNames != null && w.Property("weapon_type")?.Text is { } type && !weaponNames.Contains(type))
                    said.Add($"! weapon spawn {spawn.Handle:X8}: {type} has no multiplayer tier (weapons.xtbl mp_tier)");
        }
        return said;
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
