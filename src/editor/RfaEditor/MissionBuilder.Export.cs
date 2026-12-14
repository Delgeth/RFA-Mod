using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using RfaFormats.Missions;
using RfaFormats.Packages;

namespace RfaEditor;

// Export level...: this level's missions, hubs and sectors, with the level itself when it is one of the editor's own,
// as a .rfalevel package to share (LevelPackage). Players install it with RfaLevels.exe, which comes with RFA-Mod and
// with its Runtime (no editor needed). The details asked for are kept for the next export (build\dlc07\package_details\).
sealed partial class MissionBuilder
{
    static readonly JsonSerializerOptions DetailsJson = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    string DetailsFile => Path.Combine(root, "build", "dlc07", "package_details", level.MissionLevelName + ".json");

    async void OnExport(object sender, RoutedEventArgs e)
    {
        if (!Save()) return;
        string levelName = level.MissionLevelName;
        var content = new CustomMissionList
        {
            Missions = list.Missions.Where(OnThisLevel).ToList(),
            Hubs = list.Hubs.Where(h => h.Level.Equals(levelName, StringComparison.OrdinalIgnoreCase)).ToList(),
            Sectors = SectorsHere().ToList(),
        };
        bool own = level.MissionLevelIsOwn;
        if (content.Missions.Count == 0 && content.Hubs.Count == 0)
        {
            MessageBox.Show(Host, "This level has no missions or hubs to share yet.", "Export level");
            return;
        }
        if (!own && (content.Hubs.Count > 0 || content.Sectors.Count > 0))
        {
            if (MessageBox.Show(Host, $"{levelName} is one of the game's levels: its hubs and sectors live in its zone, which isn't shared, so only its missions go in the package. Go on?",
                                "Export level", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
            content.Hubs.Clear();
            content.Sectors.Clear();
            if (content.Missions.Count == 0) return;
        }
        if (own && level.MissionLevelUnsaved &&
            MessageBox.Show(Host, "The level has changes not saved yet: the package takes it as last saved. Go on?", "Export level", MessageBoxButton.OKCancel) != MessageBoxResult.OK)
            return;
        foreach (CustomMission m in content.Missions)
            if (m.Problem() is { } problem)
            {
                MessageBox.Show(Host, $"{m.Name}: {problem}", "Export level");
                return;
            }

        PackageManifest? details = AskDetails(levelName, own);
        if (details == null) return;
        var save = new Microsoft.Win32.SaveFileDialog
        {
            Title = "Export level", FileName = details.Id + LevelPackage.Extension,
            Filter = $"Level packages (*{LevelPackage.Extension})|*{LevelPackage.Extension}", DefaultExt = LevelPackage.Extension,
        };
        if (save.ShowDialog(Host) != true) return;

        // The pictures: the missions' thumbnails, and the view as it is now for the package's preview.
        var thumbnails = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (CustomMission m in content.Missions)
            if (File.Exists(MissionPack.ThumbnailFile(root, m.Name))) thumbnails[m.Name] = File.ReadAllBytes(MissionPack.ThumbnailFile(root, m.Name));
        byte[]? preview = null;
        if (level.MissionViewPicture() is { } picture)
        {
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(picture));
            using var memory = new MemoryStream();
            encoder.Save(memory);
            preview = memory.ToArray();
        }

        var button = (Button)sender;
        button.IsEnabled = false;
        status.Text = "Exporting...";
        try
        {
            (string FileName, byte[] Data)? archive = own ? level.MissionLevelArchive() : null;
            string path = save.FileName;
            await Task.Run(() => LevelPackage.Write(path, details, archive, content, thumbnails, preview));
            status.Text = $"Exported: {path}";
            level.MissionLog($"Missions: {details.Name} {details.Version} exported to {path} ({new FileInfo(path).Length / 1024:N0} KB): " +
                             (archive != null ? $"the level {archive.Value.FileName}, " : "") +
                             $"{content.Missions.Count} missions, {content.Hubs.Count} hubs, {content.Sectors.Count} sectors. Players install it with RfaLevels.exe.");
            if (!own) level.MissionLog($"Missions: changes you made to {levelName} itself aren't in the package: players play its missions on the game's own {levelName}.");
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException or FileNotFoundException)
        {
            status.Text = "Not exported: " + ex.Message;
            level.MissionLog("Missions: the level wasn't exported: " + ex.Message);
        }
        finally
        {
            button.IsEnabled = true;
        }
    }

    /// <summary>The package's name, id, version, author and description (the last export's kept); null if cancelled.</summary>
    PackageManifest? AskDetails(string levelName, bool own)
    {
        PackageManifest details;
        try { details = File.Exists(DetailsFile) ? JsonSerializer.Deserialize<PackageManifest>(File.ReadAllText(DetailsFile), DetailsJson) ?? new() : new(); }
        catch (Exception ex) when (ex is IOException or JsonException) { details = new(); }
        if (details.Name.Length == 0) details.Name = levelName;
        if (details.Id.Length == 0) details.Id = PackageManifest.IdFrom(details.Name);

        var window = new Window
        {
            Title = "Export level", Owner = Host, SizeToContent = SizeToContent.WidthAndHeight, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
        };
        if (TryFindResource("WindowBrush") is System.Windows.Media.Brush back) window.Background = back;
        if (TryFindResource("TextBrush") is System.Windows.Media.Brush fore) window.Foreground = fore;
        var panel = new StackPanel { Margin = new Thickness(12), Width = 420 };
        panel.Children.Add(new TextBlock
        {
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8),
            Text = (own ? $"The level {levelName} with its missions, hubs and sectors" : $"The missions on {levelName} (one of the game's levels, which players have already)") +
                   ", in one file to share. Players install it with RfaLevels.exe (with RFA-Mod or its Runtime). Give a new version to an update; keep the id.",
        });
        var grid = new Grid();
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        TextBox Field(string label, string value, string tip, bool tall = false)
        {
            int row = grid.RowDefinitions.Count;
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var text = new TextBlock { Text = label, Margin = new Thickness(0, 4, 10, 4), VerticalAlignment = tall ? VerticalAlignment.Top : VerticalAlignment.Center, ToolTip = tip };
            var box = new TextBox { Text = value, Margin = new Thickness(0, 3, 0, 3), ToolTip = tip };
            if (tall) { box.AcceptsReturn = true; box.TextWrapping = TextWrapping.Wrap; box.Height = 70; box.VerticalScrollBarVisibility = ScrollBarVisibility.Auto; }
            Grid.SetRow(text, row);
            Grid.SetRow(box, row);
            Grid.SetColumn(box, 1);
            grid.Children.Add(text);
            grid.Children.Add(box);
            return box;
        }
        TextBox name = Field("Name", details.Name, "What players see");
        TextBox id = Field("Id", details.Id, "2 to 48 lower case letters, digits, _ or -: how the installer knows the package (an update keeps it)");
        TextBox version = Field("Version", details.Version, "1.0, 1.1, ...");
        TextBox author = Field("Author", details.Author, "You (optional)");
        TextBox description = Field("Description", details.Description, "A line or two (optional)", tall: true);
        name.TextChanged += (_, _) => { if (id.Text == PackageManifest.IdFrom(details.Name) || id.Text.Length == 0) id.Text = PackageManifest.IdFrom(name.Text); details.Name = name.Text; };
        panel.Children.Add(grid);
        var problem = new TextBlock { Foreground = System.Windows.Media.Brushes.OrangeRed, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 6, 0, 0) };
        panel.Children.Add(problem);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 10, 0, 0) };
        var ok = new Button { Content = "Export...", IsDefault = true, MinWidth = 80, Margin = new Thickness(0, 0, 6, 0) };
        var cancel = new Button { Content = "Cancel", IsCancel = true, MinWidth = 80 };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        panel.Children.Add(buttons);
        window.Content = panel;

        var result = new PackageManifest();
        ok.Click += (_, _) =>
        {
            result = new PackageManifest
            {
                Name = name.Text.Trim(), Id = id.Text.Trim(), Version = version.Text.Trim(), Author = author.Text.Trim(),
                Description = description.Text.Trim(), MadeWith = "RFA-Mod",
            };
            if (result.Problem() is { } wrong) { problem.Text = "Not yet: " + wrong; return; }
            window.DialogResult = true;
        };
        if (window.ShowDialog() != true) return null;
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(DetailsFile)!);
            File.WriteAllText(DetailsFile, JsonSerializer.Serialize(result, DetailsJson));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return result;
    }
}
