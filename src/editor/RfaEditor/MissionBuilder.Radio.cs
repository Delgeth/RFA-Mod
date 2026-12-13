using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// Radio and persona dialog: a scripted event's radio lines (a persona's voice line, as the campaign's
// sf_audio_play_persona_line, with text on screen) and conversations (voice_conversations.xtbl), and a squad's voice.
// Spoken actions of an event play one after another, each waiting for the one before.
sealed partial class MissionBuilder
{
    /// <summary>The game's personas (audio_personas.xtbl), with the campaign's speakers if the table can't be read.</summary>
    IReadOnlyList<string> PersonaNames()
    {
        IReadOnlyList<string> names = GameNames("audio_personas.xtbl", "Audio_Persona");
        return names.Count > 0 ? names
            : PersonaLines.Speaker.Values.Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).ToList();
    }

    IReadOnlyList<string>? voiceLineChoices;

    /// <summary>The game's voice lines (audio_line_tags.xtbl and the campaign's radio lines), each with its speaker when known: "mis01_31  (darius)".</summary>
    IReadOnlyList<string> VoiceLineChoices()
    {
        if (voiceLineChoices != null) return voiceLineChoices;
        var lines = new HashSet<string>(GameNames("audio_line_tags.xtbl", "Audio_line"), StringComparer.OrdinalIgnoreCase);
        lines.UnionWith(PersonaLines.Speaker.Keys);
        return voiceLineChoices = lines
            .OrderBy(l => PersonaLines.SpeakerOf(l) == null ? 1 : 0)
            .ThenBy(l => l, StringComparer.OrdinalIgnoreCase)
            .Select(l => PersonaLines.SpeakerOf(l) is { } who ? $"{l}  ({who})" : l)
            .ToList();
    }

    /// <summary>A voice line's name from a choice ("mis01_31  (darius)" → "mis01_31").</summary>
    static string LineOf(string choice)
    {
        choice = choice.Trim();
        int space = choice.IndexOf(' ');
        return space < 0 ? choice : choice[..space];
    }

    void RadioEditor(StackPanel part, EventAction a, Action refresh)
    {
        ComboBox persona = Choice(a.Persona, PersonaNames(), v => { a.Persona = v; refresh(); });
        part.Children.Add(Labelled("Said by", persona));

        var line = new ComboBox { IsEditable = true, ItemsSource = VoiceLineChoices(), Text = a.Name, MinWidth = 220 };
        void TakeLine(string text)
        {
            string name = LineOf(text);
            if (line.Text != name) line.Text = name;
            if (name == a.Name) return;
            a.Name = name;
            // A campaign line's speaker fills an empty persona.
            if (a.Persona.Trim().Length == 0 && PersonaLines.SpeakerOf(name) is { } who) { a.Persona = who; persona.Text = who; }
            Changed(); refresh();
        }
        line.LostFocus += (_, _) => TakeLine(line.Text);
        line.SelectionChanged += (_, _) => { if (line.SelectedItem is string chosen) Dispatcher.BeginInvoke(new Action(() => TakeLine(chosen))); };
        part.Children.Add(Labelled("Voice line", line));

        var text = new TextBox { Text = a.Text, TextWrapping = TextWrapping.Wrap, AcceptsReturn = false };
        text.LostFocus += (_, _) => { if (text.Text != a.Text) { a.Text = text.Text; Changed(); refresh(); } };
        part.Children.Add(Labelled("On screen", text));
        part.Children.Add(Labelled("Seconds (no line)", NumberBox(a.Seconds, t => { if (t < 1) return false; a.Seconds = t; return true; })));
        part.Children.Add(Note("A persona's voice line over the radio (as the campaign's), and its text on screen while it plays. " +
                               "Lines with a speaker in brackets are the campaign's; the persona must be the one who recorded it, or nothing is heard. " +
                               "Without a line, the text shows for its seconds. The persona is loaded with the mission. " +
                               "The next radio line or conversation of this event waits for this one to finish."));
    }

    void ConversationEditor(StackPanel part, EventAction a, Action refresh)
    {
        part.Children.Add(Labelled("Conversation", Choice(a.Name, GameNames("voice_conversations.xtbl", "NewEntity"), v => { a.Name = v; refresh(); })));
        var where = new TextBlock
        {
            Text = a.AtPosition == Vector3.Zero ? "the player's start" : Where(a.AtPosition),
            VerticalAlignment = VerticalAlignment.Center,
        };
        part.Children.Add(Labelled("Plays from", where));
        part.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { a.AtPosition = level.MissionAimPoint(); where.Text = Where(a.AtPosition); Changed(); }),
            MakeButton("The player's start", (_, _) => { a.AtPosition = Vector3.Zero; where.Text = "the player's start"; Changed(); })));
        part.Children.Add(Labelled("Give up after (s)", NumberBox(a.Seconds, t => { if (t < 1) return false; a.Seconds = t; return true; })));
        part.Children.Add(Note("A conversation of the game's (voice_conversations.xtbl: its lines and speakers), played as the campaign plays them. " +
                               "Its speakers' personas must be loaded with the mission (Game settings: Personas). " +
                               "The next radio line or conversation waits for it to finish, or for its seconds and 20 more."));
    }
}
