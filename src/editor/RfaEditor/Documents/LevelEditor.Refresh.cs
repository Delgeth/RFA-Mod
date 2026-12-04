using System.IO;
using System.Numerics;
using RfaFormats.Meshes;
using RfaFormats.Zones;

namespace RfaEditor;

// Models made outside the editor (the Blender add-on's destructible objects and level geometry, written loose to
// overrides\build\pc\cache\) are copied into the level's containers the first time a level places them, and a
// container that has a model's file isn't given it again. So a model exported again under the same name kept its
// old copy in the level: the game went on drawing (and breaking) the first export. On saving, every model this
// zone names whose loose files differ from the level's copies gets the loose ones in its place, and its objects'
// dest_checksum the new file's (else the game, seeing the two differ, throws the saved anchors away, finds them
// by contact and shows "Zone ... has out of date anchor data").
public partial class LevelEditor
{
    static readonly string[] ChunkFileKinds = [".cchk_pc", ".gchk_pc", ".cpeg_pc", ".gpeg_pc"];
    static readonly string[] StitchFileKinds = [".cstch_pc", ".gstch_pc", ".cpeg_pc", ".gpeg_pc"];

    /// <summary>The folder the Blender add-on writes its models to.</summary>
    string ExportFolder => Path.Combine(Workspace.OverridesFolder, "build", "pc", "cache");

    /// <summary>
    /// Puts the loose (exported again) files of the models this zone names into the level's containers where the
    /// copies there differ, and updates the dest_checksum of the zone's objects of those chunks. Returns what was
    /// done, for the log ("" if nothing).
    /// </summary>
    string RefreshExported()
    {
        string folder = ExportFolder;
        if (!Directory.Exists(folder)) return "";
        var chunks = zone.Objects.Select(o => o.Property("chunk_name")?.Text).OfType<string>()
                         .Select(n => Path.GetFileNameWithoutExtension(n)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var pieces = zone.Objects.Where(IsGeometry).Select(PieceOf).ToHashSet(StringComparer.OrdinalIgnoreCase);
        chunks.RemoveWhere(n => !File.Exists(Path.Combine(folder, n + ".cchk_pc")));
        pieces.RemoveWhere(n => !File.Exists(Path.Combine(folder, n + ".cstch_pc")));
        if (chunks.Count == 0 && pieces.Count == 0) return "";

        var said = new List<string>();
        var refreshed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var containers = ChunkContainers().Concat(StitchContainers()).Distinct().ToList();
        foreach (var (archive, container) in containers)
        {
            var pack = Workspace.Container(archive, container);
            var replacing = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            void Check(string model, string[] kinds)
            {
                // Only where the level has the model's own file (brought in before): anything else is the game's.
                if (pack.Find(model + kinds[0]) == null) return;
                foreach (string kind in kinds)
                {
                    string name = model + kind, path = Path.Combine(folder, name);
                    if (pack.Find(name) is not { } entry || !File.Exists(path)) continue;
                    byte[] loose = File.ReadAllBytes(path);
                    if (!loose.AsSpan().SequenceEqual(pack.Read(entry)))
                    {
                        replacing[name] = loose;
                        refreshed.Add(model);
                    }
                }
            }
            foreach (string chunk in chunks) Check(chunk, ChunkFileKinds);
            foreach (string piece in pieces) Check(piece, StitchFileKinds);
            if (replacing.Count == 0) continue;
            said.Add($"{string.Join(", ", replacing.Keys.Select(n => Path.GetFileNameWithoutExtension(n)).Distinct(StringComparer.OrdinalIgnoreCase))} " +
                     $"exported again: {replacing.Count} file(s) replaced in {container}: " +
                     ContainerEdits.Replace(Workspace, archive, container, replacing).TrimEnd('.'));
        }

        // The objects of a chunk exported again: its new destruction checksum (header +0x24).
        int updated = 0;
        uint checksumHash = NameHashes.PropertyHash("dest_checksum");
        foreach (string chunk in chunks.Where(refreshed.Contains))
        {
            byte[] header = File.ReadAllBytes(Path.Combine(folder, chunk + ".cchk_pc"));
            if (header.Length < 0x28) continue;
            byte[] checksum = header[0x24..0x28];
            foreach (ZoneObject o in zone.Objects)
            {
                if (o.Property("chunk_name")?.Text is not { } named ||
                    !Path.GetFileNameWithoutExtension(named).Equals(chunk, StringComparison.OrdinalIgnoreCase)) continue;
                if (o.Property(checksumHash) is { Size: 4 } p && !p.Value.AsSpan().SequenceEqual(checksum))
                {
                    p.SetValue(checksum);
                    updated++;
                }
            }
        }
        if (updated > 0) said.Add($"the dest_checksum of {updated} object(s) set to their new files'");
        return said.Count == 0 ? "" : string.Join("; ", said) + ". ";
    }

    /// <summary>How far above the ground (m) a piece's bottom may be and still be held to it.</summary>
    const float AnchorReach = 0.15f;

    /// <summary>
    /// The pieces held to the ground ("world_anchors") of the zone's destructible objects of exported models. With
    /// their file's checksum in the zone, the game trusts the anchors saved there and doesn't look for any, so one
    /// saved without them stood on nothing: hit once, the whole object came down. As the game's own levels have
    /// them (212 of ruin01's 304 rfg_movers): the pieces whose bottom reaches the ground under them (within
    /// <see cref="AnchorReach"/>), else, for one standing on something other than the ground (level geometry, a
    /// roof), its lowest pieces (within the same reach of the lowest). Made again on every save, as the objects
    /// move. Returns what was done, for the log ("" if nothing).
    /// </summary>
    string SetAnchors()
    {
        string folder = ExportFolder;
        if (!Directory.Exists(folder)) return "";
        uint mover = NameHashes.ClassHash("rfg_mover");
        uint anchorsHash = NameHashes.PropertyHash("world_anchors"), dataHash = NameHashes.PropertyHash("anchor_data");
        var boxesOf = new Dictionary<string, (Vector3 Min, Vector3 Max)[]?>(StringComparer.OrdinalIgnoreCase);
        int set = 0;
        foreach (ZoneObject o in zone.Objects)
        {
            if (o.ClassHash != mover || o.Property("chunk_name")?.Text is not { } named) continue;
            string chunk = Path.GetFileNameWithoutExtension(named), path = Path.Combine(folder, chunk + ".cchk_pc");
            if (!File.Exists(path)) continue;  // only exported models: the game's own keep what their levels saved
            if (!boxesOf.TryGetValue(chunk, out var boxes))
                boxesOf[chunk] = boxes = ChunkPieceBoxes.Read(File.ReadAllBytes(path));
            if (boxes == null || boxes.Length == 0) continue;
            (Vector3 position, Matrix4x4 rotation) = o.Placement;
            var bottoms = new float[boxes.Length];
            var middles = new Vector3[boxes.Length];
            for (int i = 0; i < boxes.Length; i++)
            {
                (Vector3 lo, Vector3 hi) = boxes[i];
                float bottom = float.MaxValue;
                for (int k = 0; k < 8; k++)
                {
                    var corner = new Vector3((k & 1) != 0 ? hi.X : lo.X, (k & 2) != 0 ? hi.Y : lo.Y, (k & 4) != 0 ? hi.Z : lo.Z);
                    bottom = Math.Min(bottom, (position + Vector3.Transform(corner, rotation)).Y);
                }
                bottoms[i] = bottom;
                middles[i] = position + Vector3.Transform((lo + hi) / 2, rotation);
            }
            var held = Enumerable.Range(0, boxes.Length)
                                 .Where(i => bottoms[i] <= GroundHeight(middles[i].X, middles[i].Z) + AnchorReach).ToList();
            if (held.Count == 0)
            {
                float lowest = bottoms.Min();
                held = Enumerable.Range(0, boxes.Length).Where(i => bottoms[i] <= lowest + AnchorReach).ToList();
            }
            set += SetBehaviour(o, folder, chunk) ? 1 : 0;
            byte[] list = held.SelectMany(i => BitConverter.GetBytes((ushort)i)).ToArray();
            if (o.Property(anchorsHash) is { } anchors)
            {
                if (anchors.Value.AsSpan().SequenceEqual(list)) continue;
                anchors.SetValue(list);
            }
            else o.AddProperty(ZoneProperty.ListType, anchorsHash, list);
            if (o.Property(dataHash) == null) o.AddProperty(ZoneProperty.ListType, dataHash, new byte[8]);
            set++;
        }
        return set == 0 ? "" : $"Held {set} destructible object(s) to the ground (world_anchors) and set what they behave as (props). ";
    }

    /// <summary>
    /// The level_objects.xtbl entry ("props") an exported destructible object's pieces behave as: its hit points,
    /// how hard they are to knock loose (Dislodge_Hitpoints), whether bullets do it, its weight. New movers got the
    /// table's "Default" (clutter: 50 hit points, knocked loose by 1, by bullets, movable by hand), so one hit
    /// burst a whole structure into loose pieces whatever its links. The Blender add-on names the entry in a
    /// "<chunk>.rfaobject" file beside the model ("props=concrete_medium"); else it follows the pieces' physical
    /// material, as the table's generic structure entries pair them.
    /// </summary>
    static readonly Dictionary<uint, string> PropsByMaterial = new()  // by the material name's hash (rfa_formats.name_hash)
    {
        [0xF0EEF094] = "concrete_small",  // Concrete-Weak
        [0xB83AF548] = "concrete_medium",  // Concrete-Normal
        [0x038C53B7] = "concrete_large",  // Concrete-Strong
        [0x0F44487A] = "concrete_large",  // Stone-Normal
        [0xD4776E01] = "concrete_large",  // Stone-StrongLight
        [0xA9A13693] = "metal_small_stronger",  // Steel-Weak
        [0x857C5D45] = "metal_medium",  // Steel-Normal
        [0x7BD52212] = "metal_medium",  // Steel-StrongLight
        [0x3ECAFBBA] = "metal_large",  // Steel-Strong
        [0x18677068] = "metal_large",  // Steel-SuperStrong
        [0xD0BB734D] = "composite_small",  // Composite-Weak
        [0x9C7179D1] = "composite_medium",  // Composite-Normal
        [0x27C7DF2E] = "composite_large",  // Composite-Strong
        [0x8E9D7DC6] = "cardboard_small",  // Cardboard-Weak
        [0x15B4B5DA] = "electric_small",  // Electronics-Weak
        [0x333C312B] = "metal_invulnerable",  // Indestructo
    };

    bool SetBehaviour(ZoneObject o, string folder, string chunk)
    {
        string? props = null;
        string side = Path.Combine(folder, chunk + ".rfaobject");
        if (File.Exists(side))
            foreach (string line in File.ReadAllLines(side))
                if (line.Split('=', 2) is [var key, var value] && key.Trim().Equals("props", StringComparison.OrdinalIgnoreCase))
                    props = value.Trim();
        if (string.IsNullOrEmpty(props) && ChunkPieceBoxes.MaterialHash(File.ReadAllBytes(Path.Combine(folder, chunk + ".cchk_pc"))) is uint material)
            props = PropsByMaterial.GetValueOrDefault(material);
        props ??= "concrete_medium";
        if (o.Property("Props") is not { } property)
        {
            o.AddProperty(ZoneProperty.TextType, NameHashes.PropertyHash("Props"), System.Text.Encoding.Latin1.GetBytes(props + "\0"));
            return true;
        }
        if (property.Text.Equals(props, StringComparison.OrdinalIgnoreCase)) return false;
        property.SetText(props);
        return true;
    }
}
