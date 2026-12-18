using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using RfaFormats.Missions;
using RfaFormats.Packages;

namespace RfaEditor;

// Export level...: this level's missions, hubs and sectors, with the level itself when it is one of the editor's own,
// as an RFAL v2 level packfile to share (LevelExport, which the launcher reaches too, through --export-level).
sealed partial class MissionBuilder
{
    async void OnExport(object sender, RoutedEventArgs e)
    {
        if (!Save()) return;
        string levelName = level.MissionLevelName;
        CustomMissionList content = LevelExport.ContentOf(list, levelName);
        bool own = level.MissionLevelIsOwn;
        if (!LevelExport.Check(Host, levelName, own, content)) return;
        if (own && level.MissionLevelUnsaved &&
            MessageBox.Show(Host, "The level has changes not saved yet: the export takes it as last saved. Go on?", "Export level", MessageBoxButton.OKCancel) != MessageBoxResult.OK)
            return;
        LevelMenu? menu = level.MissionLevelMenu(content);
        LevelExport.Answers? answers = LevelExport.AskExport(Host, root, levelName, own, menu?.Mode, level.MissionOverridesFolder, gameFolder);
        if (answers == null) return;
        LevelInfo details = answers.Info;
        Dictionary<string, byte[]>? replacements = own ? answers.Replacements : null;
        string? path = LevelExport.AskWhere(Host, LevelExport.PackfileName(details, own ? levelName + LevelFile.Extension : null));
        if (path == null) return;

        // The pictures: the missions' thumbnails, and the view as it is now for the level's preview.
        var thumbnails = LevelExport.Thumbnails(root, content);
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
            LevelSettings? settings = own ? LevelExport.ReadSettings(root, levelName) : null;
            path = await Task.Run(() => LevelExport.WriteLevel(path, details, archive, content, thumbnails, preview, menu, replacements, settings));
            status.Text = $"Exported: {path}";
            level.MissionLog($"Missions: {details.Title} {details.Version} exported to {path} ({new FileInfo(path).Length / 1024:N0} KB): " +
                             (archive != null ? $"the level {archive.Value.FileName}, " : "") +
                             $"{content.Missions.Count} missions, {content.Hubs.Count} hubs, {content.Sectors.Count} sectors" +
                             (menu?.Mode is { } listed ? $", in the {listed} map list" : "") +
                             ". Players add it with the launcher's CUSTOM LEVELS > ADD.");
            if (!own) level.MissionLog($"Missions: changes you made to {levelName} itself aren't exported: players play its missions on the game's own {levelName}.");
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException or FileNotFoundException or NotSupportedException)
        {
            status.Text = "Not exported: " + ex.Message;
            level.MissionLog("Missions: the level wasn't exported: " + ex.Message);
        }
        finally
        {
            button.IsEnabled = true;
        }
    }
}
