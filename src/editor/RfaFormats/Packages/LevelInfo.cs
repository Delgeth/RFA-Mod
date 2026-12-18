using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace RfaFormats.Packages;

/// <summary>
/// A level's info file, &lt;name&gt;_info.json inside its packfile (RFAL v2: docs/rfal-2.md). camelCase JSON; keys this
/// code doesn't know are ignored, so a newer minor version reads.
/// </summary>
public sealed class LevelInfo
{
    public string Format { get; set; } = LevelFile.FormatName;
    public string FormatVersion { get; set; } = LevelFile.WrittenVersion;
    /// <summary>author.name: 3 to 64 of a-z 0-9 . _ -; an update keeps it.</summary>
    public string Id { get; set; } = "";
    /// <summary>The level's own version, SemVer (1.2.0).</summary>
    public string Version { get; set; } = "1.0.0";
    /// <summary>The zone it adds, the packfile's name; null in a missions-only packfile.</summary>
    public string? Zone { get; set; }
    /// <summary>single, ruin or infestation: which user_maps folder (and menu) it belongs in.</summary>
    public string Mode { get; set; } = "single";

    public static readonly string[] Modes = ["single", "ruin", "infestation"];
    public LocalText Title { get; set; } = new();
    public LocalText? Description { get; set; }
    public List<LevelAuthor> Authors { get; set; } = [];
    public string? License { get; set; }
    public string? MadeWith { get; set; }
    public LevelPackRef? Pack { get; set; }
    public LevelRequires? Requires { get; set; }
    public List<string>? Uses { get; set; }
    public string? FirstMission { get; set; }
    public string? Preview { get; set; }
    /// <summary>The RFAL files in the packfile besides this one (not the level's game files).</summary>
    public List<LevelFileEntry> Files { get; set; } = [];
    public Dictionary<string, JsonElement>? Extensions { get; set; }

    static readonly Regex IdPattern = new("^[a-z0-9][a-z0-9._-]{2,63}$");
    static readonly Regex NamePattern = new("^[A-Za-z0-9_-]{1,59}$");

    [JsonIgnore] public IEnumerable<string> RequiredFeatures => Requires?.Features ?? [];

    /// <summary>The first thing wrong with it, or null.</summary>
    public string? Problem()
    {
        if (Format != LevelFile.FormatName) return $"its format is \"{Format}\", not \"{LevelFile.FormatName}\"";
        if (!LevelFile.TryParseFormatVersion(FormatVersion, out int major, out _)) return $"its formatVersion \"{FormatVersion}\" isn't major.minor";
        if (major > LevelFile.ReadsMajor) return $"it is RFAL {FormatVersion}; this RFA-Mod reads RFAL {LevelFile.ReadsMajor}.x: update RFA-Mod";
        if (major < 2) return $"its formatVersion {FormatVersion} is older than RFAL 2";
        if (!IdPattern.IsMatch(Id)) return "its id must be 3 to 64 of a-z, 0-9, '.', '_' or '-', starting with a letter or digit (author.name)";
        if (!SemVersion.TryParse(Version, out _)) return $"its version \"{Version}\" isn't SemVer (1.2.0)";
        if (Zone != null && !NamePattern.IsMatch(Zone)) return $"its zone \"{Zone}\" isn't a zone name";
        if (!Modes.Contains(Mode)) return $"its mode is \"{Mode}\", not single, ruin or infestation";
        if (Title.Best().Trim().Length == 0) return "it has no title";
        if (Authors.Count == 0 || Authors.Any(a => a.Name.Trim().Length == 0)) return "it names no author";
        foreach (LevelFileEntry f in Files)
            if (f.Name.Length == 0 || f.Name.IndexOfAny(['/', '\\', ':']) >= 0 || f.Name.Contains(".."))
                return $"it lists a file \"{f.Name}\" that isn't a plain name";
        foreach (LevelDependency d in Requires?.Levels ?? [])
            if (d.Id.Length == 0 || !SemRange.TryParse(d.Version ?? "*", out _)) return $"it requires a level \"{d.Id} {d.Version}\" that isn't an id and a version range";
        return null;
    }

    /// <summary>The packfile name an id gives a missions-only packfile: dots as underscores.</summary>
    public static string PackfileNameOf(string id) => id.Replace('.', '_');

    /// <summary>An id from a title: lower case, spaces as _, the rest dropped; "local." in front when it has no author part.</summary>
    public static string IdFrom(string author, string title)
    {
        static string Part(string s) => Regex.Replace(s.Trim().ToLowerInvariant().Replace(' ', '_'), "[^a-z0-9_-]", "");
        string a = Part(author), t = Part(title);
        if (t.Length == 0) t = "level";
        string id = (a.Length > 0 ? a : "local") + "." + t;
        return id.Length > 64 ? id[..64] : id;
    }
}

public sealed class LevelAuthor
{
    public string Name { get; set; } = "";
    public string? Url { get; set; }
}

public sealed class LevelPackRef
{
    public string Id { get; set; } = "";
    public LocalText? Title { get; set; }
    public int Order { get; set; }
}

public sealed class LevelRequires
{
    public List<string>? Features { get; set; }
    public List<LevelDependency>? Levels { get; set; }
}

public sealed class LevelDependency
{
    public string Id { get; set; } = "";
    /// <summary>A SemVer range (&gt;=1.0.0, ^1.2.0, 1.x, *); null is any.</summary>
    public string? Version { get; set; }
}

public sealed class LevelFileEntry
{
    public string Name { get; set; } = "";
    public string Role { get; set; } = "";
    public long Size { get; set; }
    public string Sha256 { get; set; } = "";
    /// <summary>What it belongs to: a thumbnail's mission or hub.</summary>
    public string? Of { get; set; }
}

/// <summary>Text players read: a plain string, or language tag to string ({"en": "...", "de": "..."}).</summary>
[JsonConverter(typeof(LocalTextConverter))]
public sealed class LocalText
{
    public Dictionary<string, string> Values { get; } = new(StringComparer.OrdinalIgnoreCase);

    public LocalText() { }
    public LocalText(string text) { Values[""] = text; }

    /// <summary>English, else the plain text, else the first language's.</summary>
    public string Best() =>
        Values.TryGetValue("en", out string? en) ? en : Values.TryGetValue("", out string? plain) ? plain : Values.Values.FirstOrDefault() ?? "";

    public override string ToString() => Best();
}

sealed class LocalTextConverter : JsonConverter<LocalText>
{
    public override LocalText Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.String) return new LocalText(reader.GetString() ?? "");
        if (reader.TokenType != JsonTokenType.StartObject) throw new JsonException("text must be a string or an object of language to string");
        var text = new LocalText();
        while (reader.Read() && reader.TokenType != JsonTokenType.EndObject)
        {
            if (reader.TokenType != JsonTokenType.PropertyName) throw new JsonException("text must be an object of language to string");
            string language = reader.GetString() ?? "";
            reader.Read();
            if (reader.TokenType == JsonTokenType.String) text.Values[language] = reader.GetString() ?? "";
            else reader.Skip();  // (something newer; ignored)
        }
        return text;
    }

    public override void Write(Utf8JsonWriter writer, LocalText value, JsonSerializerOptions options)
    {
        if (value.Values.Count == 1 && value.Values.ContainsKey(""))
        {
            writer.WriteStringValue(value.Values[""]);
            return;
        }
        writer.WriteStartObject();
        foreach (var (language, text) in value.Values) writer.WriteString(language.Length > 0 ? language : "en", text);
        writer.WriteEndObject();
    }
}

/// <summary>A SemVer 2.0 version: major.minor.patch, an optional -prerelease (build metadata after + is ignored).</summary>
public readonly record struct SemVersion(int Major, int Minor, int Patch, string Prerelease) : IComparable<SemVersion>
{
    static readonly Regex Pattern = new(@"^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+[0-9A-Za-z.-]+)?$");

    public static bool TryParse(string? text, out SemVersion version)
    {
        version = default;
        if (text == null) return false;
        Match m = Pattern.Match(text.Trim());
        if (!m.Success || !int.TryParse(m.Groups[1].Value, out int a) || !int.TryParse(m.Groups[2].Value, out int b) || !int.TryParse(m.Groups[3].Value, out int c))
            return false;
        version = new SemVersion(a, b, c, m.Groups[4].Value);
        return true;
    }

    /// <summary>A loose version ("1.0", "2", "1.0.3b") made SemVer: missing parts 0, anything else dropped; 1.0.0 if none.</summary>
    public static SemVersion FromLoose(string? text)
    {
        if (TryParse(text, out SemVersion exact)) return exact;
        var numbers = Regex.Matches(text ?? "", @"\d+").Select(m => int.TryParse(m.Value, out int n) ? n : 0).Take(3).ToList();
        while (numbers.Count < 3) numbers.Add(0);
        return numbers.All(n => n == 0) ? new SemVersion(1, 0, 0, "") : new SemVersion(numbers[0], numbers[1], numbers[2], "");
    }

    public int CompareTo(SemVersion other)
    {
        int c = Major.CompareTo(other.Major);
        if (c == 0) c = Minor.CompareTo(other.Minor);
        if (c == 0) c = Patch.CompareTo(other.Patch);
        if (c != 0) return c;
        // A prerelease comes before its release.
        if (Prerelease.Length == 0 && other.Prerelease.Length == 0) return 0;
        if (Prerelease.Length == 0) return 1;
        if (other.Prerelease.Length == 0) return -1;
        return Math.Sign(string.CompareOrdinal(Prerelease, other.Prerelease));
    }

    public static bool operator <(SemVersion a, SemVersion b) => a.CompareTo(b) < 0;
    public static bool operator >(SemVersion a, SemVersion b) => a.CompareTo(b) > 0;
    public static bool operator <=(SemVersion a, SemVersion b) => a.CompareTo(b) <= 0;
    public static bool operator >=(SemVersion a, SemVersion b) => a.CompareTo(b) >= 0;

    public override string ToString() => $"{Major}.{Minor}.{Patch}" + (Prerelease.Length > 0 ? "-" + Prerelease : "");
}

/// <summary>
/// A version range: comparisons joined by spaces, all of which must hold (&gt;=1.0.0 &lt;2.0.0), or one of the shorthands
/// ^1.2.0 (same major, at least that), ~1.2.0 (same minor, at least that), 1.x / 1.2.x / 1 / 1.2, * (any), 1.2.0 (exactly).
/// </summary>
public sealed class SemRange
{
    readonly List<(string Op, SemVersion Version)> parts = [];

    public static bool TryParse(string text, out SemRange range)
    {
        range = new SemRange();
        foreach (string token in text.Split(' ', StringSplitOptions.RemoveEmptyEntries))
        {
            if (token == "*" || token.Equals("x", StringComparison.OrdinalIgnoreCase)) continue;
            string op = token.StartsWith(">=") || token.StartsWith("<=") ? token[..2]
                      : token[0] is '>' or '<' or '=' or '^' or '~' ? token[..1] : "";
            string rest = token[op.Length..];
            if (op.Length == 0 && Regex.Match(rest, @"^(\d+)(?:\.(\d+))?(?:\.[xX*])?$") is { Success: true } partial)
            {
                // 1, 1.x, 1.2, 1.2.x: that major (and minor).
                int major = int.Parse(partial.Groups[1].Value);
                if (partial.Groups[2].Success)
                {
                    int minor = int.Parse(partial.Groups[2].Value);
                    range.parts.Add((">=", new SemVersion(major, minor, 0, "")));
                    range.parts.Add(("<", new SemVersion(major, minor + 1, 0, "")));
                }
                else
                {
                    range.parts.Add((">=", new SemVersion(major, 0, 0, "")));
                    range.parts.Add(("<", new SemVersion(major + 1, 0, 0, "")));
                }
                continue;
            }
            if (!SemVersion.TryParse(rest, out SemVersion v)) return false;
            switch (op)
            {
                case "^":
                    range.parts.Add((">=", v));
                    range.parts.Add(("<", v.Major > 0 ? new SemVersion(v.Major + 1, 0, 0, "") : new SemVersion(0, v.Minor + 1, 0, "")));
                    break;
                case "~":
                    range.parts.Add((">=", v));
                    range.parts.Add(("<", new SemVersion(v.Major, v.Minor + 1, 0, "")));
                    break;
                default:
                    range.parts.Add((op.Length == 0 ? "=" : op, v));
                    break;
            }
        }
        return true;
    }

    public bool Matches(SemVersion v) => parts.All(p => p.Op switch
    {
        ">=" => v >= p.Version,
        "<=" => v <= p.Version,
        ">" => v > p.Version,
        "<" => v < p.Version,
        _ => v.CompareTo(p.Version) == 0,
    });
}
