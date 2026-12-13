using System.IO;
using System.Numerics;
using RfaFormats.Zones;

namespace RfaEditor;

// The persistent zone (p_<zone>.rfgzone_pc) keeps its own copies of some of the zone's objects under the same handles:
// the player starts above all (a new level puts them in both, flagged persistent). The game places the player from that
// copy, so a start moved in the zone and saved there alone stayed where it was in the game. Saving brings the copies along.
public partial class LevelEditor
{
    static readonly uint PlayerStartClass = NameHashes.ClassHash("player_start");

    /// <summary>
    /// When saving: every copy in the persistent zone of an object of this zone (the same handle) moved and turned as
    /// it is here, and player starts flagged persistent that it hasn't yet added to it. Returns what was done, for the log.
    /// </summary>
    string SavePersistentCopies()
    {
        string zoneOnly = LevelGeometry.ZoneNames(zoneName).Last();
        if (zoneOnly.StartsWith("p_", StringComparison.OrdinalIgnoreCase) || !zoneName.EndsWith(".rfgzone_pc", StringComparison.OrdinalIgnoreCase)) return "";
        string name = "p_" + zoneOnly + ".rfgzone_pc";
        var here = new Dictionary<uint, ZoneObject>();
        foreach (ZoneObject o in zone.Objects) here.TryAdd(o.Handle, o);
        var said = new List<string>();
        foreach ((string inArchive, string? inContainer) in context.Assets.PlacesOf(name).Distinct())
        {
            try
            {
                byte[] bytes = inContainer == null ? Workspace.Read(inArchive, name)
                    : Workspace.Container(inArchive, inContainer) is var pack && pack.Find(name) is { } entry ? pack.Read(entry) : throw new FileNotFoundException(name);
                ZoneFile persistent = ZoneFile.Read(bytes);
                int moved = 0, added = 0;
                var there = new HashSet<uint>();
                foreach (ZoneObject copy in persistent.Objects)
                {
                    there.Add(copy.Handle);
                    if (!here.TryGetValue(copy.Handle, out ZoneObject? mine) || mine.ClassHash != copy.ClassHash) continue;
                    (Vector3 at, Matrix4x4 turn) = mine.Placement;
                    (Vector3 was, Matrix4x4 wasTurn) = copy.Placement;
                    bool turned = !SameTurn(turn, wasTurn) && copy.CanTurn;
                    if (Vector3.Distance(at, was) < 0.001f && !turned) continue;
                    if (turned) copy.TurnTo(turn);
                    copy.MoveTo(at);
                    moved++;
                }
                foreach (ZoneObject start in zone.Objects.Where(o => o.ClassHash == PlayerStartClass && (o.Flags & 1) != 0 && !there.Contains(o.Handle)))
                {
                    persistent.Insert(persistent.Objects.Count, ZoneFile.Copy(start, start.Handle));
                    added++;
                }
                if (moved + added == 0) continue;
                string what = string.Join(" and ", new[] { moved > 0 ? $"{moved} moved" : "", added > 0 ? $"{added} player start(s) added" : "" }.Where(s => s.Length > 0));
                said.Add($"{what} in {name} ({PutZoneFile(name, inArchive, inContainer, persistent.ToBytes())})");
            }
            catch (Exception ex) when (ex is InvalidDataException or FileNotFoundException or NotSupportedException)
            {
                said.Add($"{name} couldn't be read ({ex.Message})");
            }
        }
        return said.Count == 0 ? "" : " Its persistent copies (the player starts the game uses): " + string.Join("; ", said) + ".";
    }

    static bool SameTurn(Matrix4x4 a, Matrix4x4 b) =>
        MathF.Abs(a.M11 - b.M11) < 1e-4f && MathF.Abs(a.M12 - b.M12) < 1e-4f && MathF.Abs(a.M13 - b.M13) < 1e-4f &&
        MathF.Abs(a.M21 - b.M21) < 1e-4f && MathF.Abs(a.M22 - b.M22) < 1e-4f && MathF.Abs(a.M23 - b.M23) < 1e-4f &&
        MathF.Abs(a.M31 - b.M31) < 1e-4f && MathF.Abs(a.M32 - b.M32) < 1e-4f && MathF.Abs(a.M33 - b.M33) < 1e-4f;
}
