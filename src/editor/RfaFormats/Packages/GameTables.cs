using System.Text;

namespace RfaFormats.Packages;

/// <summary>The game's files as the game reads them, for the tools: from its archives, or the override in overrides\.</summary>
public static class GameTables
{
    /// <summary>
    /// A table as the game reads it (as the editor's Workspace.ReadAsGameSeesIt does): from the first of the game's
    /// archives holding it, or its override (overrides\&lt;archive&gt;\&lt;file&gt;). Null if none has it.
    /// </summary>
    public static string? Table(string gameFolder, string root, string fileName) =>
        Read(gameFolder, root, fileName) is { } bytes ? Encoding.Latin1.GetString(bytes) : null;

    /// <summary>Any of the game's files, found as <see cref="Table"/> finds it. Null if no archive has it.</summary>
    public static byte[]? Read(string gameFolder, string root, string fileName)
    {
        foreach (string archive in GameFolder.Archives(gameFolder))
        {
            Packfile pack;
            try { pack = Packfile.Open(Path.Combine(gameFolder, archive)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { continue; }
            if (pack.Find(fileName) is not { } entry) continue;
            string loose = Path.Combine(root, "overrides", archive, fileName);
            return File.Exists(loose) ? File.ReadAllBytes(loose) : pack.Read(entry);
        }
        return null;
    }

    /// <summary>Where your own new archives are: overrides\build\pc\cache\.</summary>
    public static string ArchiveFolder(string root) => Path.Combine(root, "overrides", "build", "pc", "cache");
}
