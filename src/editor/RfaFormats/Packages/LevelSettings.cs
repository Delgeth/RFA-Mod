using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace RfaFormats.Packages;

/// <summary>
/// settings@1: what a level changes while it is loaded (&lt;name&gt;_settings.json
/// in the level packfile, role "settings"). Data only: a level never runs code. The mount step checks it and writes
/// what the loader applies (user_maps\.mount\settings\&lt;zone&gt;.txt) once the level has loaded.
/// <code>
/// {
///   "timeOfDay": "18:30",          the game clock when the level starts (the game's set_time_of_day)
///   "clockStopped": true,          the clock held there (pause_time_of_day), or let run (false)
///   "music": "trigger_name",       a game music trigger started with the level (gamemusic_activate_trigger)
///   "commands": [                  the game's own console commands for lighting, fog, the clock's speed and
///     "tod_fog_density 0.02",      destruction, as typed in its console: only those in AllowedCommands, numbers only
///     "TOD_intensity_scale 1.2"
///   ]
/// }
/// </code>
/// Unknown keys are ignored (a newer level's settings still load, without them).
/// </summary>
public sealed class LevelSettings
{
    public string? TimeOfDay { get; set; }
    public bool? ClockStopped { get; set; }
    public string? Music { get; set; }
    public List<string>? Commands { get; set; }

    [JsonExtensionData] public Dictionary<string, JsonElement>? Unknown { get; set; }

    /// <summary>
    /// The console commands a level may use (the game's own: each sets a value, and takes numbers). Lighting and fog
    /// (the time of day's: tod_*), the clock's speed, and how much force destruction takes.
    /// </summary>
    public static readonly string[] AllowedCommands =
    [
        "tod_enabled", "tod_light_color", "tod_ambient", "tod_back_ambient", "tod_light_angles",
        "tod_fog_color", "tod_fog_ground", "tod_fog_atmosphere_scale", "tod_fog_density", "tod_fog_density_offset",
        "tod_cloud_horizon_strenghts", "tod_cloud_overhead_strenghts", "TOD_intensity_scale",
        "R_fog_density_scale", "r_fog_atmosphere_scale",
        "game_clock_scale_factor",
        "rfg_object_energy_scale", "rfg_vehicle_energy_scale", "rfg_walker_energy_scale", "rfg_walker_attack_energy_scale",
        "salvage_explosion_impulse_multiplier",
    ];

    public const string MusicCommand = "gamemusic_activate_trigger";

    static readonly Regex Number = new(@"^-?\d{1,9}(\.\d{1,9})?$", RegexOptions.CultureInvariant);
    static readonly Regex Word = new(@"^[A-Za-z0-9_]{1,63}$", RegexOptions.CultureInvariant);

    static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase, PropertyNameCaseInsensitive = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    public static LevelSettings Parse(byte[] data) =>
        JsonSerializer.Deserialize<LevelSettings>(data, Json) ?? throw new InvalidDataException("its settings are empty");

    public byte[] ToBytes() => JsonSerializer.SerializeToUtf8Bytes(this, Json);

    public bool IsEmpty => TimeOfDay == null && ClockStopped == null && Music == null && Commands is null or { Count: 0 };

    /// <summary>A file to start from, with every setting shown (the editor's details window writes it).</summary>
    public static string Template() =>
        "{\n" +
        "  \"timeOfDay\": \"12:00\",\n" +
        "  \"clockStopped\": false,\n" +
        "  \"commands\": [\n" +
        "  ]\n" +
        "}\n";

    static bool TryTime(string? text, out int hour, out int minute)
    {
        hour = minute = 0;
        string[] parts = (text ?? "").Split(':');
        return parts.Length == 2 && int.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out hour) &&
               int.TryParse(parts[1], NumberStyles.None, CultureInfo.InvariantCulture, out minute) && hour is >= 0 and <= 23 && minute is >= 0 and <= 59;
    }

    /// <summary>The command's name if it is one a level may use with numbers only, else null.</summary>
    static string? Allowed(string line, out string[] words)
    {
        words = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (words.Length is < 1 or > 9) return null;
        string name = words[0];
        string? known = AllowedCommands.FirstOrDefault(c => c.Equals(name, StringComparison.OrdinalIgnoreCase));
        if (known == null) return null;
        return words.Skip(1).All(w => Number.IsMatch(w)) ? known : null;
    }

    /// <summary>Why the settings can't be used, or null.</summary>
    public string? Problem()
    {
        if (TimeOfDay != null && !TryTime(TimeOfDay, out _, out _)) return $"timeOfDay \"{TimeOfDay}\" isn't a time of day (HH:MM, 00:00 to 23:59)";
        if (Music != null && !Word.IsMatch(Music)) return $"music \"{Music}\" isn't a music trigger's name (letters, digits and _)";
        foreach (string line in Commands ?? [])
            if (Allowed(line, out _) == null)
                return $"the command \"{line}\" isn't one a level may use (it may set the lighting, fog, the clock's speed and destruction " +
                       $"with numbers: {string.Join(", ", AllowedCommands)})";
        return null;
    }

    /// <summary>
    /// What the loader applies, a line each: time &lt;hour&gt; &lt;minute&gt;, clock stopped|running, command &lt;command&gt; [numbers or a word].
    /// Only valid settings (see <see cref="Problem"/>).
    /// </summary>
    public List<string> LoaderLines()
    {
        var lines = new List<string>();
        if (TryTime(TimeOfDay, out int hour, out int minute)) lines.Add($"time {hour} {minute}");
        if (ClockStopped is { } stopped) lines.Add(stopped ? "clock stopped" : "clock running");
        if (Music != null && Word.IsMatch(Music)) lines.Add($"command {MusicCommand} {Music}");
        foreach (string line in Commands ?? [])
            if (Allowed(line, out string[] words) is { } name) lines.Add("command " + string.Join(" ", new[] { name }.Concat(words.Skip(1))));
        return lines;
    }
}
