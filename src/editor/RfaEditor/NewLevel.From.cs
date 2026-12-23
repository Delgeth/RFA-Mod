using System.IO;
using System.Numerics;
using RfaFormats;
using RfaFormats.Levels;
using RfaFormats.Zones;

namespace RfaEditor;

/// <summary>
/// A new Infestation level made from one of the game's maps (a Ruin map, or another Infestation map): everything of
/// that map's kept (its ground, buildings, props, lights, environment, stitch pieces and navigation), under a name of
/// its own, with the Infestation setup on top. See the project's rfa-infestation-from-levels.md.
///
///   - Its files: the map's archive as the game has it (its asset list, its precache marker, ns_base), with the map's
///     own files (its terrain, sub-zones, navigation, stitch list, blend and colour maps; named after it) renamed to the
///     new level's name, and the maps' names inside the terrain files written over (same length). The map's own files
///     go in the new level's ns_base, beside what the map's ns_base had (a Ruin map keeps its own in
///     dlc01_precache.vpp_pc, under its old names, which the new level's can't be found by); every other file is found
///     where the map's are (its asset list and precache marker are the map's).
///   - Its zone: the map's, at the same place (single-zone maps only: every Ruin and Infestation map is), its zone object
///     naming the new terrain and Infestation's spawn resources. A map without an Infestation objective (a Ruin map) gets
///     one, where the most player starts are round: the objective at the start nearest them all, the four starts nearest
///     it made the players' (Guerilla, attached to the objective, persistent, as the game's Infestation maps have them),
///     the rest made enemy spawns (Creeper squads, the farthest eight), and a spectator intro camera if it had none.
///   - Then as any new Infestation level: Survive, its objective the one area (Game > Infestation... in the level editor
///     to change), its map list row, strings, picture.
/// </summary>
sealed partial class NewLevel
{
    /// <summary>The game's maps a new Infestation level can be made from: its Ruin and Infestation maps it has the archives of.</summary>
    public static List<string> LevelsToStartFrom(Workspace workspace) =>
        LevelsOf(workspace, Mode.Ruin).Concat(LevelsOf(workspace, Mode.Infestation))
            .Where(l => File.Exists(Path.Combine(workspace.GameFolder, Cache + l + ".vpp_pc")))
            .Distinct(StringComparer.OrdinalIgnoreCase).ToList();

    /// <summary>
    /// Makes an Infestation level from the game's map <paramref name="source"/> (see the file's summary); returns what was
    /// done, or throws InvalidDataException saying why it couldn't be.
    /// </summary>
    public List<string> MakeFrom(string source, string name, string displayName, string? picture, bool replace = false, bool anarchy = false)
    {
        const Mode mode = Mode.Infestation;
        string newArchive = Cache + name + ".vpp_pc";
        if (File.Exists(Path.Combine(workspace.GameFolder, newArchive))) throw new InvalidDataException($"the game already has a level {name}");
        if (File.Exists(Path.Combine(workspace.OverridesFolder, newArchive)) && !(replace && workspace.RemoveNewArchive(newArchive)))
            throw new InvalidDataException($"there is already a level {name} in overrides\\ (delete overrides\\{newArchive} to make it again, or choose another name)");
        if (assets.ZoneSchema is not { } schema) throw new InvalidDataException("the game's zone schema (rfg_zonex_format.txt) couldn't be read");

        GameLevel src = ReadLevel(source);
        string from = src.Name;
        AsmFile asm = src.Asm;
        var zoneNames = asm.Containers.SelectMany(c => c.Primitives).Select(p => p.Name)
                           .Where(p => p.EndsWith(".rfgzone_pc", StringComparison.OrdinalIgnoreCase) && !p.StartsWith("p_", StringComparison.OrdinalIgnoreCase))
                           .Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        if (zoneNames.Count > 1)
            throw new InvalidDataException($"{from} has {zoneNames.Count} zones; only a level of one zone (as every Ruin and Infestation map) can be made into an Infestation map so far");
        byte[] sourceZone = src.Loose.GetValueOrDefault(from + ".rfgzone_pc") ?? assets.ReadAnywhere(from + ".rfgzone_pc")
                            ?? throw new InvalidDataException($"{from}'s zone ({from}.rfgzone_pc) wasn't found in the game's files");
        byte[]? sourcePersistent = src.Loose.GetValueOrDefault("p_" + from + ".rfgzone_pc") ?? assets.ReadAnywhere("p_" + from + ".rfgzone_pc");

        // ---- Its files: the map's own renamed (its maps to a tag as long as its name: the terrain names them inside).
        string tag = LevelFiles.TextureTag(name, from.Length);
        bool OwnFile(string file) => file.Contains(from, StringComparison.OrdinalIgnoreCase);
        bool IsZone(string file) => file.EndsWith(".rfgzone_pc", StringComparison.OrdinalIgnoreCase);
        string Rename(string file) => OwnFile(file) ? ReplaceIgnoringCase(file, from, file.EndsWith("vbm_pc", StringComparison.OrdinalIgnoreCase) ? tag : name) : file;
        byte[] Rewrite(string file, byte[] data) =>
            Path.GetExtension(file).ToLowerInvariant() is ".cterrain_pc" or ".ctmesh_pc" or ".cvbm_pc" ? LevelFiles.ReplaceSameLength(data, from, tag) : data;

        // ns_base: what the map's had (every file, its own renamed), and its own files that weren't in it.
        var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        if (src.Loose.TryGetValue("ns_base.str2_pc", out byte[]? nsBytes))
        {
            Packfile nsBase = Packfile.FromBytes("ns_base.str2_pc", nsBytes);
            foreach (PackfileEntry e in nsBase.Entries.Where(x => !IsZone(x.Name))) files[Rename(e.Name)] = Rewrite(e.Name, nsBase.Read(e));
        }
        int own = 0;
        foreach (var (file, data) in src.Own.Where(f => !IsZone(f.Key)))
        {
            files[Rename(file)] = Rewrite(file, data);
            own++;
        }
        if (!files.ContainsKey(name + ".cterrain_pc")) throw new InvalidDataException($"{from}'s terrain file ({from}.cterrain_pc) wasn't found in the game's files");

        // The asset list's own primitives renamed; the map's own files taken out of ns_precache (found in the precache
        // archive under their old names only) unless it is a container of the level's own.
        bool precacheOwn = src.Loose.ContainsKey("ns_precache.str2_pc");
        var kinds = new Dictionary<string, AsmPrimitive>(StringComparer.OrdinalIgnoreCase);
        int renamed = 0;
        foreach (AsmContainer c in asm.Containers)
        {
            if (!precacheOwn && c.Name.Equals("ns_precache", StringComparison.OrdinalIgnoreCase)) c.Primitives.RemoveAll(p => OwnFile(p.Name));
            foreach (AsmPrimitive p in c.Primitives)
            {
                if (OwnFile(p.Name)) { p.Name = Rename(p.Name); renamed++; }
                kinds.TryAdd(p.Name, p);
            }
        }

        // Its row, strings, spawn resources and picture (an Infestation map's row: the map's if it is one, else the first's).
        var infestationLevels = LevelsOf(workspace, Mode.Infestation);
        string template = infestationLevels.FirstOrDefault(l => l.Equals(from, StringComparison.OrdinalIgnoreCase))
                          ?? infestationLevels.FirstOrDefault(l => File.Exists(Path.Combine(workspace.GameFolder, Cache + l + ".vpp_pc")))
                          ?? throw new InvalidDataException("the game has none of Infestation's levels to lay out the new level's row as");
        string resources = AddToMode(mode, template, name, displayName, picture);

        // ---- Its zones: the map's, made Infestation's.
        var (zone, persistent) = InfestationZonesFrom(schema, sourceZone, sourcePersistent, from, name, resources, anarchy);
        (zone, persistent) = WithInfestation(zone, persistent, name, displayName);

        // ---- The asset list: the zone's primitives at its new size; ns_base its files and its zone.
        AsmContainer? zoneGroup = null;
        foreach (AsmContainer c in asm.Containers)
            foreach (AsmPrimitive p in c.Primitives.Where(p => p.Name.Equals(name + ".rfgzone_pc", StringComparison.OrdinalIgnoreCase)))
            {
                p.HeaderSize = zone.Length;
                p.DataSize = 0;
                if (!IsNsBase(c) && c.Type == 17) zoneGroup ??= c;
            }
        zoneGroup ??= asm.Containers.FirstOrDefault(c => c.Type == 17 && !IsNsBase(c) && c.Primitives.Any(p => p.Name.Equals(name + ".cterrain_pc", StringComparison.OrdinalIgnoreCase)))
                      ?? throw new InvalidDataException($"{from}'s asset list has no zone group (none names its zone or terrain)");
        var zonePrimitive = new AsmPrimitive { Name = name + ".rfgzone_pc", Type = 3, Allocator = 0, Flags = 2, SplitIndex = 0, HeaderSize = zone.Length, DataSize = 0 };
        if (!zoneGroup.Primitives.Any(p => p.Name.Equals(zonePrimitive.Name, StringComparison.OrdinalIgnoreCase))) zoneGroup.Primitives.Add(zonePrimitive);

        AsmPrimitive Entry(string file)
        {
            AsmPrimitive like = kinds.GetValueOrDefault(file) ?? Kind(file);
            return new AsmPrimitive
            {
                Name = file, Type = like.Type, Allocator = like.Allocator, Flags = like.Flags, SplitIndex = like.SplitIndex,
                HeaderSize = files.TryGetValue(file, out byte[]? h) ? h.Length : like.HeaderSize,
                DataSize = DataOf(file) is string dn && files.TryGetValue(dn, out byte[]? d) ? d.Length : 0,
            };
        }
        // Each file with the one going with it (rock.cpeg_pc, rock.gpeg_pc), as the game keeps them; its zone last.
        var headers = files.Keys.Where(f => !IsDataFile(f)).Order(StringComparer.OrdinalIgnoreCase).ToList();
        var baseFiles = new List<(string Name, byte[] Data)>();
        foreach (string header in headers)
        {
            baseFiles.Add((header, files[header]));
            if (DataOf(header) is { } dataName && files.TryGetValue(dataName, out byte[]? data)) baseFiles.Add((dataName, data));
        }
        // (a data file whose header isn't there: kept, as the map had it)
        var placed = baseFiles.Select(f => f.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var (file, data) in files.Where(f => !placed.Contains(f.Key))) baseFiles.Add((file, data));
        baseFiles.Add((zonePrimitive.Name, zone));
        byte[] baseBytes = Packfile.CreateContainer(baseFiles);
        var container = Packfile.FromBytes("ns_base.str2_pc", baseBytes);
        AsmContainer baseEntry = asm.Containers.FirstOrDefault(IsNsBase) ?? new AsmContainer { Name = "ns_base", Type = 17, Flags = 0x80 };
        if (!asm.Containers.Contains(baseEntry)) asm.Containers.Insert(0, baseEntry);
        baseEntry.DataOffset = (uint)container.DataStart;
        baseEntry.CompressedSize = container.CompressedDataSize;
        baseEntry.Sizes.Clear();
        baseEntry.Sizes.AddRange(container.Entries.Select(e => (int)e.Size));
        baseEntry.Primitives.Clear();
        foreach (string header in headers) baseEntry.Primitives.Add(Entry(header));
        baseEntry.Primitives.Add(new AsmPrimitive { Name = zonePrimitive.Name, Type = 3, Allocator = 0, Flags = 2, SplitIndex = 0, HeaderSize = zone.Length, DataSize = 0 });

        // ---- The archive: its asset list, the map's other loose files (its precache marker, ns_precache), ns_base, its zones.
        var archiveFiles = new List<(string Name, byte[] Data)> { (name + ".asm_pc", asm.ToBytes()) };
        foreach (var (file, data) in src.Loose)
        {
            if (file.Equals(from + ".asm_pc", StringComparison.OrdinalIgnoreCase) || file.Equals("ns_base.str2_pc", StringComparison.OrdinalIgnoreCase) || IsZone(file)) continue;
            archiveFiles.Add((file, data));
        }
        archiveFiles.Add(("ns_base.str2_pc", baseBytes));
        archiveFiles.Add((name + ".rfgzone_pc", zone));
        archiveFiles.Add(("p_" + name + ".rfgzone_pc", persistent));
        string path = Path.Combine(workspace.OverridesFolder, newArchive);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        Packfile.Write(path, archiveFiles, src.Compressed);
        report.Add($"made from {from}: everything of it kept (its ground, buildings, props, lights, environment, stitch pieces, navigation), " +
                   $"its {own} own file(s) renamed {name} ({renamed} in its asset list), its ground's maps {tag}");
        report.Add($"{newArchive} written ({new FileInfo(path).Length / 1024:N0} KB): {baseFiles.Count} files in its ns_base container; its asset list and " +
                   $"precache marker {from}'s, so everything else is found where {from}'s is");
        report.Add("next: Game > Infestation... in the level editor to choose its areas, waves and special enemies; " +
                   "the navigation is the map's (make it again round its buildings there if its enemies get stuck)");
        workspace.RefreshOverrides();
        return report;
    }

    /// <summary>
    /// The map's zone and persistent zone made an Infestation map's (see the file's summary): its zone object naming the new
    /// terrain and <paramref name="resources"/>; an objective, the players' starts and enemy spawns if it has no objective.
    /// </summary>
    (byte[] Zone, byte[] Persistent) InfestationZonesFrom(ZoneSchema schema, byte[] zoneBytes, byte[]? persistentBytes, string from, string name, string resources,
                                                          bool anarchy = false)
    {
        ZoneFile zone = ZoneFile.Read(zoneBytes);
        ZoneFile? oldPersistent = persistentBytes != null ? ZoneFile.Read(persistentBytes) : null;
        var taken = zone.Objects.Select(o => o.Handle).Concat(oldPersistent?.Objects.Select(o => o.Handle) ?? []).ToHashSet();
        uint zoneClass = NameHashes.ClassHash("obj_zone");
        ZoneObject zoneObject = zone.Objects.FirstOrDefault(o => o.ClassHash == zoneClass) ?? throw new InvalidDataException($"{from}'s zone has no zone object");
        Set(zoneObject, "terrain_file_name", name);
        Set(zoneObject, "spawn_resource_data", resources);
        if (zone.Objects.Any(InfestationZones.IsObjectiveMarker))
        {
            report.Add($"its zone {from}'s, its zone object naming its terrain and spawn resources ({resources}); its objective, starts and spawns {from}'s");
            return (zone.ToBytes(), (oldPersistent ?? ZoneFile.Create(0, 0)).ToBytes());
        }

        ZoneObject Add(string className, Vector3 at, params (string Name, object Value)[] values)
        {
            SchemaClass type = schema.Class(className) ?? throw new InvalidDataException($"the zone schema has no {className}");
            var (min, max) = type.NewObjectBounds(at);
            uint classHash = NameHashes.ClassHash(type.ZoneClassNames[0]);
            uint handle = zone.NewLevelHandle(classHash, taken);
            taken.Add(handle);
            ZoneObject o = zone.AddNew(classHash, handle, type.NewObject(at, assets.Choices), min, max);
            foreach (var (property, value) in values) Set(o, property, value);
            return o;
        }

        // Where it's played: round the player starts (on ground the map's players stand on), the objective at the one
        // nearest them all; with none, the zone object's place.
        var starts = zone.Objects.Where(o => o.ClassHash == InfestationZones.PlayerStartClass).ToList();
        Vector3 middle;
        if (starts.Count > 0)
        {
            Vector3 mean = starts.Aggregate(Vector3.Zero, (sum, o) => sum + o.Placement.Position) / starts.Count;
            middle = starts.MinBy(o => Vector3.DistanceSquared(o.Placement.Position, mean))!.Placement.Position;
        }
        else middle = zoneObject.Placement.Position;
        var byDistance = starts.OrderBy(o => Vector3.DistanceSquared(o.Placement.Position, middle)).ToList();
        var players = byDistance.Take(4).ToList();
        var spawnsAt = byDistance.Skip(4).Reverse().Take(8).Select(o => o.Placement.Position).ToList();

        ZoneObject objective = Add("multi_object_marker", middle, ("marker_type", InfestationZones.ObjectiveType), ("mp_team", "Neutral"));
        objective.Flags |= 1;
        // The players': the nearest starts, made the Guerilla team's, attached to the objective, persistent.
        foreach (ZoneObject start in players)
        {
            zone.Detach(start);
            Set(start, "mp_team", "Guerilla");
            Set(start, "respawn", true);
            Set(start, "initial_spawn", true);
            start.Flags |= 1;
            zone.Attach(start, objective);
        }
        if (players.Count == 0)
            for (int i = 0; i < 4; i++)
            {
                ZoneObject start = Add("player_start", middle + new Vector3((i - 1.5f) * 3, 0, -6), ("mp_team", "Guerilla"), ("respawn", true), ("initial_spawn", true),
                                       ("mission_info", "none"));
                start.Flags |= 1;
                zone.Attach(start, objective);
            }
        // Anarchy (free-for-all, the loader's): a map of one start (every Ruin map) gets three more close round it, 2.5 m
        // out at its height, so the players don't come back on top of each other. Spread starts were tried (beside the
        // map's props, dep146) and put players and bots in walls and out of bounds: the bots now come where the players
        // have been (the loader's trail), so the starts stay where the map's start is.
        if (anarchy)
        {
            var placed = zone.Objects.Where(o => o.ClassHash == InfestationZones.PlayerStartClass).ToList();
            Vector3 home = placed.Count > 0 ? placed[0].Placement.Position : middle;
            int added = 0;
            for (int i = 0; placed.Count + added < 4 && i < 3; i++)
            {
                float angle = MathF.PI * 2 * (i + 1) / 4;
                Vector3 at = home + new Vector3(MathF.Cos(angle) * 2.5f, 0, MathF.Sin(angle) * 2.5f);
                ZoneObject start = Add("player_start", at, ("mp_team", "Guerilla"), ("respawn", true), ("initial_spawn", true), ("mission_info", "none"));
                start.Flags |= 1;
                FaceTowards(start, middle);
                zone.Attach(start, objective);
                added++;
            }
            report.Add($"Anarchy: {added} more respawn start(s) round its start ({placed.Count + added} in all)");
        }
        // The rest: enemy spawns at the farthest (the old starts taken out).
        var others = starts.Except(players).ToList();
        if (others.Count > 0) zone.Remove(others);
        if (spawnsAt.Count == 0)
            spawnsAt = [.. new[] { new Vector3(-30, 0, -30), new Vector3(30, 0, -30), new Vector3(30, 0, 30), new Vector3(-30, 0, 30) }.Select(by => middle + by)];
        foreach (Vector3 at in spawnsAt)
            FaceTowards(Add("object_squad_spawn_node", at, ("squad_def", "Creeper"), ("default_orders", "Immediate Attack"), ("spawn_prob", 0f)), middle);
        bool camera = zone.Objects.Any(o => o.ClassHash == InfestationZones.MarkerClass && o.Property("marker_type")?.Text.Equals("Spectator intro camera", StringComparison.OrdinalIgnoreCase) == true);
        if (!camera) FaceTowards(Add("multi_object_marker", middle + new Vector3(0, 8, -10), ("marker_type", "Spectator intro camera"), ("mp_team", "Neutral")), middle);

        ZoneFile persistent = InfestationZones.Persistent(zone, oldPersistent, out string said);
        report.Add($"its zone {from}'s ({zone.Objects.Count} objects), its zone object naming its terrain and spawn resources ({resources}); an Infestation objective " +
                   $"added at {(starts.Count > 0 ? "its middle player start" : "its zone object")} ({middle.X:0.#}, {middle.Y:0.#}, {middle.Z:0.#}), {Math.Max(players.Count, 4)} players' starts round it, " +
                   $"{spawnsAt.Count} enemy spawns ({(others.Count > 0 ? $"at its farthest starts; its other {others.Count} start(s) taken out" : "30 m round it")})" +
                   $"{(camera ? "" : ", a spectator intro camera")}; its persistent zone {said}");
        return (zone.ToBytes(), persistent.ToBytes());
    }

    static void FaceTowards(ZoneObject o, Vector3 towards)
    {
        Vector3 forward = towards - o.Placement.Position;
        forward.Y = 0;
        if (forward.LengthSquared() < 1e-6f || !o.CanTurn) return;
        forward = Vector3.Normalize(forward);
        Vector3 right = Vector3.Normalize(Vector3.Cross(Vector3.UnitY, forward));
        Vector3 up = Vector3.Cross(forward, right);
        o.TurnTo(new Matrix4x4(right.X, right.Y, right.Z, 0, up.X, up.Y, up.Z, 0, forward.X, forward.Y, forward.Z, 0, 0, 0, 0, 1));
    }
}
