using System.Numerics;

namespace RfaFormats.Meshes;

/// <summary>
/// What chunks are made of, seen from above, in squares (1 m by default) over a zone, from their triangles where the
/// zone puts them (the game's space), for a nav mesh round, into and onto them (the editor's NavMesh tool and the
/// Infestation builder):
/// <list type="bullet">
/// <item>floors: the heights of the level faces (less than 45° from level: floors, roofs, ramps, the tops of crates)
/// over each square's middle;</item>
/// <item>walls: for every other face (walls, ceilings, steep slopes), the heights it spans in each square it passes
/// through. A wall seen edge on has no area from above, so its edges are walked: in each square the lowest and highest
/// of its edges there is the part of the wall in it (a door's sides then block the ground, the wall over the door only
/// a head's height up).</item>
/// </list>
/// Where one can stand (<see cref="Floors"/>): the ground or a floor with <see cref="Headroom"/> m clear over it, no
/// floor and no wall in the way from <see cref="StepOver"/> m up to the headroom.
/// </summary>
public sealed class ChunkSurfaces
{
    public const float Headroom = 1.9f;   // (a creeper or a player, crouched a little)
    public const float StepOver = 0.4f;   // (kerbs, rubble, a step up: walked over)
    const float Same = 0.3f;              // floors closer than this are one

    readonly float cell;
    readonly Vector2 corner;
    readonly int side;
    readonly Dictionary<int, List<float>> floors = [];
    readonly Dictionary<int, List<(float Low, float High)>> walls = [];

    public ChunkSurfaces(IEnumerable<IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)>> chunks, Vector2 corner, float width, float cell = 1)
    {
        this.cell = cell;
        this.corner = corner;
        side = Math.Clamp((int)MathF.Ceiling(width / cell), 1, 8192);
        var spans = new Dictionary<int, (float Low, float High)>();
        foreach (var triangles in chunks)
            foreach (var (a, b, c) in triangles)
            {
                Vector3 normal = Vector3.Cross(b - a, c - a);
                if (normal.LengthSquared() < 1e-12f) continue;
                normal = Vector3.Normalize(normal);
                if (MathF.Abs(normal.Y) > 0.7071f)
                {
                    // Level (within 45°), either way up: the models' winding isn't always the same. A ceiling taken as a
                    // floor only takes headroom away from the floor under it (see Floors), as it should.
                    Cover(a, b, c, (k, y) => Add(floors, k, y));
                    continue;
                }
                spans.Clear();
                void Note(int k, float y)
                {
                    spans[k] = spans.TryGetValue(k, out var span) ? (MathF.Min(span.Low, y), MathF.Max(span.High, y)) : (y, y);
                }
                Cover(a, b, c, Note);
                Walk(a, b, Note);
                Walk(b, c, Note);
                Walk(c, a, Note);
                foreach (var (k, span) in spans) Add(walls, k, span);
            }
    }

    static void Add<T>(Dictionary<int, List<T>> map, int k, T value)
    {
        if (!map.TryGetValue(k, out List<T>? list)) map[k] = list = [];
        list.Add(value);
    }

    public int FloorSquares => floors.Count;
    public int WallSquares => walls.Count;

    int Key(int i, int j) => i < 0 || j < 0 || i >= side || j >= side ? -1 : j * side + i;
    int KeyAt(float x, float z) => Key((int)MathF.Floor((x - corner.X) / cell), (int)MathF.Floor((z - corner.Y) / cell));

    void Cover(Vector3 a, Vector3 b, Vector3 c, Action<int, float> at)
    {
        float minX = MathF.Min(a.X, MathF.Min(b.X, c.X)), maxX = MathF.Max(a.X, MathF.Max(b.X, c.X));
        float minZ = MathF.Min(a.Z, MathF.Min(b.Z, c.Z)), maxZ = MathF.Max(a.Z, MathF.Max(b.Z, c.Z));
        float area = (b.X - a.X) * (c.Z - a.Z) - (c.X - a.X) * (b.Z - a.Z);
        if (MathF.Abs(area) < 1e-6f) return;  // (seen edge on: its edges are walked)
        int i0 = Math.Max((int)MathF.Floor((minX - corner.X) / cell), 0), i1 = Math.Min((int)MathF.Floor((maxX - corner.X) / cell), side - 1);
        int j0 = Math.Max((int)MathF.Floor((minZ - corner.Y) / cell), 0), j1 = Math.Min((int)MathF.Floor((maxZ - corner.Y) / cell), side - 1);
        for (int j = j0; j <= j1; j++)
            for (int i = i0; i <= i1; i++)
            {
                float x = corner.X + (i + 0.5f) * cell, z = corner.Y + (j + 0.5f) * cell;
                float u = ((b.X - x) * (c.Z - z) - (c.X - x) * (b.Z - z)) / area;
                float v = ((c.X - x) * (a.Z - z) - (a.X - x) * (c.Z - z)) / area;
                float w = 1 - u - v;
                if (u < -1e-4f || v < -1e-4f || w < -1e-4f) continue;
                at(j * side + i, u * a.Y + v * b.Y + w * c.Y);
            }
    }

    void Walk(Vector3 p, Vector3 q, Action<int, float> at)
    {
        float length = MathF.Sqrt((q.X - p.X) * (q.X - p.X) + (q.Z - p.Z) * (q.Z - p.Z));
        int steps = Math.Min((int)MathF.Ceiling(length / (cell * 0.5f)), 100_000);
        if (steps == 0)
        {
            // Straight up and down (a post's edge): the whole of it in its square.
            int k = KeyAt(p.X, p.Z);
            if (k >= 0) { at(k, p.Y); at(k, q.Y); }
            return;
        }
        for (int s = 0; s <= steps; s++)
        {
            Vector3 point = Vector3.Lerp(p, q, (float)s / steps);
            int k = KeyAt(point.X, point.Z);
            if (k >= 0) at(k, point.Y);
        }
    }

    /// <summary>
    /// The heights one can stand at, at (x, z), lowest first: the ground (<paramref name="ground"/>) and the floors over
    /// it, each with <see cref="Headroom"/> clear (no floor over it nearer, and no wall from <see cref="StepOver"/> up to
    /// that). A floor less than <see cref="StepOver"/> over the ground is walked on in its place.
    /// </summary>
    public List<float> Floors(float x, float z, float ground)
    {
        int k = KeyAt(x, z);
        var heights = new List<float> { ground };
        if (k >= 0 && floors.TryGetValue(k, out List<float>? here)) heights.AddRange(here.Where(h => h > ground - 0.5f));
        heights.Sort();
        // Floors this close together are one (the higher).
        var merged = new List<float>();
        foreach (float h in heights)
            if (merged.Count > 0 && h - merged[^1] < Same) merged[^1] = h;
            else merged.Add(h);
        var standing = new List<float>();
        for (int i = 0; i < merged.Count; i++)
        {
            float h = merged[i];
            if (i + 1 < merged.Count && merged[i + 1] < h + Headroom) continue;  // (a floor over it: under a slab or inside a crate)
            if (Blocked(k, h)) continue;
            standing.Add(h);
        }
        return standing;
    }

    /// <summary>Whether a wall is in the way of standing at height <paramref name="h"/> at (x, z).</summary>
    public bool Blocked(float x, float z, float h) => Blocked(KeyAt(x, z), h);

    bool Blocked(int k, float h) =>
        k >= 0 && walls.TryGetValue(k, out var here) && here.Any(w => w.High > h + StepOver && w.Low < h + Headroom);
}
