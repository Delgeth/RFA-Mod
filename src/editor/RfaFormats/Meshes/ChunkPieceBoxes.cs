using System.Numerics;

namespace RfaFormats.Meshes;

/// <summary>
/// The boxes of a destructible object's pieces, in the object's own space, read from its .cchk_pc's destruction data
/// (see <see cref="ChunkObjects"/>): the header's 0x28 is where it starts; there, the number of breakable objects and
/// 4 run-time bytes each; then, from a multiple of 16, the first object's 44-byte header (its piece count at +12),
/// and from the next multiple of 128 its pieces, 64 bytes each, starting with their box (min x, y, z, max x, y, z).
/// Only files with one breakable object are read (finding the second needs the first's whole length): the Blender
/// add-on's, and most of the game's props.
/// </summary>
public static class ChunkPieceBoxes
{
    const uint Signature = 0xB0CEEFA5;
    const int PieceSize = 64;

    /// <summary>The pieces' boxes of the file's one breakable object; null if it has none, or more than one.</summary>
    public static (Vector3 Min, Vector3 Max)[]? Read(byte[] cFile)
    {
        if (cFile.Length < 0x200 || BitConverter.ToUInt32(cFile, 0) != Signature) return null;
        int dest = BitConverter.ToInt32(cFile, 0x28);
        if (dest <= 0 || dest + 8 > cFile.Length || BitConverter.ToInt32(cFile, dest) != 1) return null;
        int header = Align(dest + 8, 16);
        if (header + 44 > cFile.Length) return null;
        int count = BitConverter.ToInt32(cFile, header + 12);
        int pieces = Align(header + 44, 128);
        if (count <= 0 || pieces + count * PieceSize > cFile.Length) return null;
        var boxes = new (Vector3, Vector3)[count];
        for (int i = 0; i < count; i++)
        {
            int at = pieces + i * PieceSize;
            float F(int k) => BitConverter.ToSingle(cFile, at + 4 * k);
            boxes[i] = (new Vector3(F(0), F(1), F(2)), new Vector3(F(3), F(4), F(5)));
        }
        return boxes;
    }

    /// <summary>
    /// The physical material (rfg_materials.xtbl, by its name's hash) of the file's one breakable object's first
    /// piece: each piece's 12-byte record after the pieces holds it at +8. Null where <see cref="Read"/> is.
    /// </summary>
    public static uint? MaterialHash(byte[] cFile)
    {
        if (Read(cFile) is not { Length: > 0 } boxes) return null;
        int dest = BitConverter.ToInt32(cFile, 0x28), header = Align(dest + 8, 16), pieces = Align(header + 44, 128);
        int record = pieces + boxes.Length * PieceSize;
        return record + 12 <= cFile.Length ? BitConverter.ToUInt32(cFile, record + 8) : null;
    }

    static int Align(int at, int to) => (at + to - 1) / to * to;
}
