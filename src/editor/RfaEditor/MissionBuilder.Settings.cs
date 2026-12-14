using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// The mission's own fields in the game's missions table (its row in the pack): music, ambience, personas, cutscenes,
// loading screens, the next mission, the walker and flyer HUDs, salvage, the restart checkpoint, the achievement, the
// thumbnail, the critical area's line. Choices come from the game's tables as the game sees them (yours if you changed them).
sealed partial class MissionBuilder
{
    readonly Dictionary<string, IReadOnlyList<string>> gameNames = new(StringComparer.OrdinalIgnoreCase);

    /// <summary>The entries' names of one of the game's tables (each <paramref name="element"/>'s Name), sorted; none if it can't be read.</summary>
    IReadOnlyList<string> GameNames(string file, string element)
    {
        string key = file + "/" + element;
        if (gameNames.TryGetValue(key, out IReadOnlyList<string>? known)) return known;
        List<string> names = [];
        try
        {
            if (level.MissionGameTable(file) is { } table)
            {
                int body = table.IndexOf("<TableTemplates>", StringComparison.Ordinal);
                if (body > 0) table = table[..body];
                names = Regex.Matches(table, $@"<{Regex.Escape(element)}>\s*<Name>([^<]+)</Name>").Select(m => m.Groups[1].Value.Trim())
                             .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).ToList();
            }
        }
        catch (Exception) { }
        return gameNames[key] = names;
    }

    /// <summary>Every value the game's own missions give a field (its cutscenes, thumbnails), sorted.</summary>
    IReadOnlyList<string> CampaignValues(string pattern)
    {
        string key = "missions/" + pattern;
        if (gameNames.TryGetValue(key, out IReadOnlyList<string>? known)) return known;
        List<string> values = [];
        try
        {
            if (level.MissionGameTable("missions.xtbl") is { } table)
                values = Regex.Matches(table, pattern).Select(m => m.Groups[1].Value.Trim()).Where(v => v.Length > 0)
                              .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).ToList();
        }
        catch (Exception) { }
        return gameNames[key] = values;
    }

    /// <summary>A text field with the game's choices (typed freely too): on a change, <paramref name="take"/>.</summary>
    ComboBox Choice(string value, IReadOnlyList<string> choices, Action<string> take)
    {
        var box = new ComboBox { IsEditable = true, ItemsSource = choices, Text = value, MinWidth = 220 };
        string had = value;
        void Take(string text)
        {
            text = text.Trim();
            if (text == had) return;
            had = text;
            take(text);
            Changed();
        }
        box.LostFocus += (_, _) => Take(box.Text);
        box.SelectionChanged += (_, _) => { if (box.SelectedItem is string chosen) Take(chosen); };
        return box;
    }

    /// <summary>A list of names (personas, cutscenes) with the game's choices: add the one picked or typed, remove the one picked.</summary>
    void NameList(Panel into, string label, List<string> list, IReadOnlyList<string> choices, string? note = null, int most = int.MaxValue)
    {
        var shown = new ListBox { MinHeight = 40, MaxHeight = 120 };
        void Fill() { shown.Items.Clear(); foreach (string n in list) shown.Items.Add(n); }
        Fill();
        var pick = new ComboBox { IsEditable = true, ItemsSource = choices, MinWidth = 220 };
        into.Children.Add(Labelled(label, shown));
        into.Children.Add(Labelled("", pick));
        into.Children.Add(Buttons(
            MakeButton("Add", (_, _) =>
            {
                string name = (pick.SelectedItem as string ?? pick.Text).Trim();
                if (name.Length == 0 || list.Contains(name, StringComparer.OrdinalIgnoreCase)) return;
                if (list.Count >= most) { MessageBox.Show(Host, $"At most {most}.", "Missions"); return; }
                list.Add(name); Changed(); Fill();
            }),
            MakeButton("Remove", (_, _) => { if (shown.SelectedItem is string n) { list.Remove(n); Changed(); Fill(); } }),
            MakeButton("Up", (_, _) =>
            {
                if (shown.SelectedItem is not string n) return;
                int at = list.IndexOf(n);
                if (at <= 0) return;
                (list[at - 1], list[at]) = (list[at], list[at - 1]);
                Changed(); Fill(); shown.SelectedIndex = at - 1;
            })));
        if (note != null) into.Children.Add(Note(note));
    }

    void GameSettingsEditor(StackPanel part, CustomMission m)
    {
        MissionSettings g = m.Game;
        part.Children.Add(Note("The mission's fields in the game's missions table (its row in the pack), as the campaign's missions have them. " +
                               "The choices are the game's own (its tables as the game sees them, yours if you changed them); anything can be typed."));

        part.Children.Add(Heading("Sound", "Game sound"));
        part.Children.Add(Labelled("Music", Choice(g.Music, GameNames("game_music_modes.xtbl", "Music_Mode"), v => g.Music = v)));
        part.Children.Add(Note("The music bank loaded with the mission (music_mode_name: \"Mission 4\"). Empty: the level's."));
        part.Children.Add(Labelled("Ambience", Choice(g.AmbientBank, GameNames("audio_banks.xtbl", "NewEntity").Where(n => n.StartsWith("AMB", StringComparison.OrdinalIgnoreCase)).ToList(), v => g.AmbientBank = v)));
        part.Children.Add(Note("Its ambient sound bank (Ambient_Audio_Bank_Name: AMB_Mission04)."));
        NameList(part, "Personas", g.Personas, GameNames("audio_personas.xtbl", "Audio_Persona"),
                 "The voices loaded with it (Persona_List): who can speak in it (voice lines, radio). The campaign's missions load their cast: " +
                 "jarvis, darius, rfcaptainm04, radiom04...", 16);

        part.Children.Add(Heading("Cutscenes and screens", "Game screens"));
        IReadOnlyList<string> videos = CampaignValues(@"<Filename>\s*<Filename>([^<]+\.bik)</Filename>");
        NameList(part, "Starting cutscenes", g.StartingCutscenes, videos, "Videos (.bik) played as it starts (Starting_Cutscenes), in order.");
        part.Children.Add(Labelled("Completion cutscene", Choice(g.CompletionCutscene, videos, v => g.CompletionCutscene = v)));
        var screens = new StackPanel();
        void FillScreens()
        {
            screens.Children.Clear();
            for (int i = 0; i < g.LoadingScreens.Count; i++)
            {
                LoadingScreen screen = g.LoadingScreens[i];
                var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 1, 0, 1) };
                row.Children.Add(Choice(screen.Name, GameNames("loading_screen.xtbl", "LoadingScreen"), v => screen.Name = v));
                var primary = new CheckBox { Content = "First", IsChecked = screen.Primary, Margin = new Thickness(8, 0, 8, 0), VerticalAlignment = VerticalAlignment.Center };
                primary.Click += (_, _) =>
                {
                    foreach (LoadingScreen other in g.LoadingScreens) other.Primary = false;
                    screen.Primary = primary.IsChecked == true;
                    Changed(); FillScreens();
                };
                row.Children.Add(primary);
                row.Children.Add(MakeButton("Remove", (_, _) => { g.LoadingScreens.Remove(screen); Changed(); FillScreens(); }));
                screens.Children.Add(row);
            }
            screens.Children.Add(Buttons(MakeButton("+ Loading screen", (_, _) =>
            {
                g.LoadingScreens.Add(new LoadingScreen { Name = GameNames("loading_screen.xtbl", "LoadingScreen").FirstOrDefault() ?? "", Primary = g.LoadingScreens.Count == 0 });
                Changed(); FillScreens();
            })));
        }
        FillScreens();
        part.Children.Add(Labelled("Loading screens", screens));
        part.Children.Add(Note("The hints shown while it loads (Loading_Screens), the one marked First first."));
        part.Children.Add(Labelled("Thumbnail", Choice(g.Thumbnail, CampaignValues(@"<Thumbnail>\s*<Filename>([^<]+)</Filename>"), v => g.Thumbnail = v)));
        part.Children.Add(Note("The picture for save games (a .tga the game has: ui_mission_04.tga)."));
        ThumbnailPicture(part, m);

        part.Children.Add(Heading("Progress", "Game progress"));
        var nextChoices = GameNames("missions.xtbl", "mission").Concat(list.Missions.Select(x => x.Name)).Where(n => !n.Equals(m.Name, StringComparison.OrdinalIgnoreCase))
                                                               .Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        part.Children.Add(Labelled("Next mission", Choice(g.NextMission, nextChoices, v => g.NextMission = v)));
        part.Children.Add(Note("Next_Mission: the mission after this one in the game's story order."));
        var ends = new ComboBox
        {
            Items = { "Mission-over screen, then the main menu", "Play on in the level (as Guerrilla's)", "Go on to the next mission" },
            SelectedIndex = (int)g.WhenComplete, MinWidth = 220,
        };
        var endNote = Note("");
        void SayEnd()
        {
            CustomMission? next = list.Missions.FirstOrDefault(x => x.Name.Equals(g.NextMission.Trim(), StringComparison.OrdinalIgnoreCase));
            endNote.Text = g.WhenComplete switch
            {
                MissionEnd.Stay => "MISSION COMPLETE shows (CONTINUE, or a few seconds, closes it) and the mission ends where the player is: the level plays on with no mission, its enemies and markers gone.",
                MissionEnd.Next when g.NextMission.Trim().Length == 0 => "Pick the next mission above.",
                MissionEnd.Next when next != null && !next.Level.Equals(m.Level, StringComparison.OrdinalIgnoreCase) =>
                    $"{next.Name} is on another level ({next.Level}): only a mission on this level can follow on in place, so this ends on the mission-over screen.",
                MissionEnd.Next when next == null => $"{g.NextMission} isn't one of these custom missions: only one of them on this level can follow on in place.",
                MissionEnd.Next => $"MISSION COMPLETE shows (CONTINUE closes it), then {next!.Name} starts where the player is, in the same level.",
                _ => "MISSION COMPLETE on the mission-over screen, then the main menu (as before).",
            } + " Either way the game marks the mission completed and gives its achievement.";
        }
        ends.SelectionChanged += (_, _) => { g.WhenComplete = (MissionEnd)Math.Max(0, ends.SelectedIndex); Changed(); SayEnd(); };
        SayEnd();
        part.Children.Add(Labelled("When complete", ends));
        part.Children.Add(endNote);
        part.Children.Add(Labelled("Achievement", Choice(g.Achievement, GameNames("achievements.xtbl", "Achievement"), v => g.Achievement = v)));
        part.Children.Add(Labelled("Restart checkpoint", NumberBox(g.RestartCheckpoint, v => { if (v < -1) return false; g.RestartCheckpoint = (int)v; return true; })));
        part.Children.Add(Note("Restart_Checkpoint: where a restart starts (-1 the mission's start; 0 leaves it unset). The mission has " +
                               $"{RfaFormats.Missions.MissionLayer.CheckpointCount(m)} checkpoint(s), its start counted."));
        part.Children.Add(Labelled("Salvage multiplier", NumberBox(g.SalvageMultiplier, v => { if (v < 0) return false; g.SalvageMultiplier = v; return true; })));
        part.Children.Add(Note("Salvage picked up in it is worth this much (the campaign's: 0.6 to 1)."));

        part.Children.Add(Heading("Loaded with it", "Game loading"));
        var walker = new ComboBox { Items = { "Automatic (when the player starts in a walker)", "Yes", "No" }, SelectedIndex = g.StartsInWalker switch { true => 1, false => 2, _ => 0 } };
        walker.SelectionChanged += (_, _) => { g.StartsInWalker = walker.SelectedIndex switch { 1 => true, 2 => false, _ => null }; Changed(); };
        part.Children.Add(Labelled("Walker sounds", walker));
        part.Children.Add(Note("Player_Starts_in_Walker: the walker's sounds loaded at the start rather than when the player gets in."));
        var flyer = new CheckBox { Content = "Load the flyer HUD (Use_Flyer_Hud)", IsChecked = g.FlyerHud, Margin = new Thickness(0, 3, 0, 3) };
        flyer.Click += (_, _) => { g.FlyerHud = flyer.IsChecked == true; Changed(); };
        part.Children.Add(flyer);

        part.Children.Add(Heading("Critical area", "Game critical area"));
        part.Children.Add(Labelled("Voice line", Choice(g.CritAreaLine, MissionSettings.CritAreaLines, v => g.CritAreaLine = v)));
        part.Children.Add(Labelled("Text", Choice(g.CritAreaText, ["MISS_RETURN_TO_AREA"], v => g.CritAreaText = v)));
        part.Children.Add(Note("What the game says when the player leaves its critical area (crit_area_line, crit_area_text)."));
    }

    /// <summary>
    /// The mission's own thumbnail: a picture of the level (taken from the view, or a picture file) kept as
    /// build\dlc07\thumbnails\&lt;mission&gt;.png. Build pack puts it into the game's interface pictures and the mission's row
    /// names it, in place of the Thumbnail above: the save and load screens show it beside the mission's saves.
    /// </summary>
    void ThumbnailPicture(StackPanel part, CustomMission m)
    {
        string file = MissionPack.ThumbnailFile(root, m.Name);
        var preview = new System.Windows.Controls.Image { MaxWidth = 260, MaxHeight = 150, Stretch = System.Windows.Media.Stretch.Uniform,
                                                          HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 4, 0, 4) };
        var note = Note("");
        void Show()
        {
            preview.Source = null;
            if (System.IO.File.Exists(file))
            {
                try
                {
                    var bitmap = new System.Windows.Media.Imaging.BitmapImage();
                    bitmap.BeginInit();
                    bitmap.CacheOption = System.Windows.Media.Imaging.BitmapCacheOption.OnLoad;  // (the file isn't kept open)
                    bitmap.CreateOptions = System.Windows.Media.Imaging.BitmapCreateOptions.IgnoreImageCache;
                    bitmap.UriSource = new Uri(file);
                    bitmap.EndInit();
                    preview.Source = bitmap;
                }
                catch (Exception ex) when (ex is System.IO.IOException or NotSupportedException or InvalidOperationException) { }
            }
            note.Text = System.IO.File.Exists(file)
                ? "The save and load screens show this picture beside the mission's saves (Build pack puts it in the game), with the mission's name."
                : "No picture of its own: the save and load screens show the Thumbnail above. Point the view at the level and take one.";
        }
        void Keep(System.Windows.Media.Imaging.BitmapSource picture)
        {
            System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(file)!);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(picture));
            using (var stream = System.IO.File.Create(file)) encoder.Save(stream);
            Show();
            status.Text = $"The thumbnail is kept in {file}; Build pack puts it in the game.";
        }
        part.Children.Add(Labelled("Its picture", preview));
        part.Children.Add(Buttons(
            MakeButton("Take it from the view", (_, _) =>
            {
                if (level.MissionViewPicture() is { } picture) Keep(picture);
            }),
            MakeButton("A picture file...", (_, _) =>
            {
                var dialog = new Microsoft.Win32.OpenFileDialog { Filter = "Pictures|*.png;*.jpg;*.jpeg;*.bmp|All files|*.*", Title = "A thumbnail for " + m.Name };
                if (dialog.ShowDialog() != true) return;
                try
                {
                    var decoder = System.Windows.Media.Imaging.BitmapDecoder.Create(new Uri(dialog.FileName), System.Windows.Media.Imaging.BitmapCreateOptions.None,
                                                                                    System.Windows.Media.Imaging.BitmapCacheOption.OnLoad);
                    Keep(decoder.Frames[0]);
                }
                catch (Exception ex) when (ex is System.IO.IOException or NotSupportedException or System.IO.FileFormatException) { status.Text = "That picture couldn't be read: " + ex.Message; }
            }),
            MakeButton("Remove it", (_, _) =>
            {
                if (System.IO.File.Exists(file)) System.IO.File.Delete(file);
                Show();
            })));
        part.Children.Add(note);
        Show();
    }
}
