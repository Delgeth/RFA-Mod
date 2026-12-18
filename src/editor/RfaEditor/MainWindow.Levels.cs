using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using RfaFormats.Packages;

namespace RfaEditor;

// The explorer and the levels: Custom levels (the packfiles installed in user_maps, see LevelNodes), and a context
// menu: Export, Test in game and Settings on your own levels; Switch on/off, Remove and Show in folder on installed
// ones; Install level anywhere (and a .vpp_pc dropped on the explorer is installed). Installing, switching and
// removing go through RfaLevels.exe (beside the editor), as the launcher's CUSTOM LEVELS do, so the mount step runs.
public partial class MainWindow
{
    bool explorerMenuReady;

    string LevelsRoot => workspace.GameFolder;

    /// <summary>The Custom levels node (null if user_maps can't be read), and which overrides archives they replace.</summary>
    UserMapsNode? BuildUserMapsNode()
    {
        try
        {
            List<UserMaps.MapLevel> levels = UserMaps.Scan(workspace.GameFolder, LevelsRoot);
            ArchiveNode.UserMapsCopies = levels.Where(l => l.Active)
                                               .GroupBy(l => l.Name, StringComparer.OrdinalIgnoreCase)
                                               .ToDictionary(g => g.Key, g => Path.GetRelativePath(LevelsRoot, g.Last().Path), StringComparer.OrdinalIgnoreCase);
            return new UserMapsNode(LevelsRoot, levels);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            ArchiveNode.UserMapsCopies = new(StringComparer.OrdinalIgnoreCase);
            Log("Custom levels: user_maps couldn't be read: " + ex.Message);
            return null;
        }
    }

    void SetUpExplorerMenu()
    {
        if (explorerMenuReady) return;
        explorerMenuReady = true;
        Tree.ContextMenu = new ContextMenu();
        Tree.ContextMenuOpening += OnExplorerMenuOpening;
        Tree.AllowDrop = true;
        Tree.DragOver += (_, e) =>
        {
            e.Effects = DroppedLevels(e.Data).Count > 0 ? DragDropEffects.Copy : DragDropEffects.None;
            e.Handled = true;
        };
        Tree.Drop += async (_, e) =>
        {
            List<string> files = DroppedLevels(e.Data);
            if (files.Count > 0) await RunLevelsAsync("add " + string.Join(" ", files.Select(Quote)), "Installing " + string.Join(", ", files.Select(Path.GetFileName)));
        };
    }

    static List<string> DroppedLevels(IDataObject data) =>
        data.GetData(DataFormats.FileDrop) is string[] files
            ? files.Where(f => f.EndsWith(".vpp_pc", StringComparison.OrdinalIgnoreCase) || f.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)).ToList()
            : [];

    static string Quote(string text) => "\"" + text + "\"";

    /// <summary>The menu for the row right-clicked (it is picked too), made each time it opens.</summary>
    void OnExplorerMenuOpening(object sender, ContextMenuEventArgs e)
    {
        DependencyObject? at = e.OriginalSource as DependencyObject;
        while (at != null && at is not TreeViewItem) at = at is Visual or System.Windows.Media.Media3D.Visual3D ? VisualTreeHelper.GetParent(at) : LogicalTreeHelper.GetParent(at);
        if (at is TreeViewItem row) row.IsSelected = true;
        object? node = (at as TreeViewItem)?.DataContext;
        var menu = Tree.ContextMenu!;
        menu.Items.Clear();
        void Item(string header, Action action, bool enabled = true)
        {
            var item = new MenuItem { Header = header, IsEnabled = enabled };
            item.Click += (_, _) => Try(action);
            menu.Items.Add(item);
        }

        switch (node)
        {
            case LevelNode level:
            {
                UserMaps.MapLevel l = level.Level;
                Item(l.Off ? "Switch on" : "Switch off", () => _ = RunLevelsAsync((l.Off ? "on " : "off ") + Quote(l.Name), (l.Off ? "Switching on " : "Switching off ") + l.Name));
                Item("Remove...", () =>
                {
                    if (MessageBox.Show(this, $"Remove {l.Title} ({Path.GetRelativePath(LevelsRoot, l.Path)}) to the recycle bin?", "Remove level",
                                        MessageBoxButton.OKCancel, MessageBoxImage.Question) == MessageBoxResult.OK)
                        _ = RunLevelsAsync("remove " + Quote(l.Name), "Removing " + l.Name);
                }, enabled: !l.Built);
                menu.Items.Add(new Separator());
                Item("Show in folder", () => Process.Start("explorer.exe", $"/select,\"{l.Path}\""));
                break;
            }
            case LevelFileNode file:
                Item("Save a copy...", () => SaveLevelFile(file));
                Item("Show the level in folder", () => Process.Start("explorer.exe", $"/select,\"{file.Owner.Level.Path}\""));
                break;
            case ArchiveNode archive when OwnLevelOf(archive) is { } own:
                Item("Export...", () => LevelExport.Export(this, workspace, own, Log));
                Item("Test in game", () =>
                {
                    LevelExport.Export(this, workspace, own, Log, toProjects: true);
                    BuildTree();
                });
                Item(File.Exists(LevelExport.SettingsFile(LevelsRoot, own)) ? "Edit settings..." : "Add settings...", () => EditLevelSettings(own));
                menu.Items.Add(new Separator());
                Item("Show in folder", () => Process.Start("explorer.exe", $"/select,\"{workspace.ArchivePath(archive.Archive)}\""));
                break;
            case ArchiveNode archive when !archive.IsLoose:
                Item("Show in folder", () => Process.Start("explorer.exe", $"/select,\"{workspace.ArchivePath(archive.Archive)}\""));
                break;
            case UserMapsNode or LevelPlaceNode:
                Item("Install level...", InstallLevel);
                Item("Open folder", () =>
                {
                    string folder = node is LevelPlaceNode place ? UserMaps.PlaceFolder(LevelsRoot, place.Place) : UserMaps.Folder(LevelsRoot);
                    Directory.CreateDirectory(folder);
                    Process.Start("explorer.exe", Quote(folder));
                });
                break;
        }
        if (node is not (UserMapsNode or LevelPlaceNode))
        {
            if (menu.Items.Count > 0) menu.Items.Add(new Separator());
            Item("Install level...", InstallLevel);
        }
    }

    /// <summary>The level an archive is, if it's one of yours the editor can export (New level's, in overrides\).</summary>
    string? OwnLevelOf(ArchiveNode archive)
    {
        if (archive.IsLoose || !workspace.IsNewArchive(archive.Archive)) return null;
        string name = Path.GetFileNameWithoutExtension(archive.Archive);
        return LevelExport.OwnArchive(workspace, name) != null ? name : null;
    }

    void EditLevelSettings(string level)
    {
        string file = LevelExport.SettingsFile(LevelsRoot, level);
        if (!File.Exists(file))
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file, LevelSettings.Template());
        }
        Process.Start(new ProcessStartInfo(file) { UseShellExecute = true });
        Log($"Settings of {level}: {file} (the time of day, clock, music, lighting and fog while it is loaded; docs\\rfal-2.md). They go with its next export.");
    }

    void SaveLevelFile(LevelFileNode file)
    {
        var dialog = new Microsoft.Win32.SaveFileDialog { FileName = file.Entry.Name, Title = "Save a copy of " + file.Entry.Name };
        if (dialog.ShowDialog(this) != true) return;
        File.WriteAllBytes(dialog.FileName, file.Read());
        Log("Saved " + dialog.FileName);
    }

    void InstallLevel()
    {
        var dialog = new Microsoft.Win32.OpenFileDialog
        {
            Title = "Install a level", Multiselect = true,
            Filter = "Level files (*.vpp_pc, *.zip)|*.vpp_pc;*.zip|All files|*.*",
        };
        if (dialog.ShowDialog(this) != true) return;
        _ = RunLevelsAsync("add " + string.Join(" ", dialog.FileNames.Select(Quote)), "Installing " + string.Join(", ", dialog.FileNames.Select(Path.GetFileName)));
    }

    /// <summary>Runs RfaLevels.exe (beside the editor) for user_maps, logs what it says, and builds the explorer again.</summary>
    async Task RunLevelsAsync(string arguments, string doing)
    {
        string exe = Path.Combine(AppContext.BaseDirectory, "RfaLevels.exe");
        if (!File.Exists(exe))
        {
            Log($"{doing}: RfaLevels.exe isn't beside the editor ({exe})");
            return;
        }
        Log(doing + "...");
        string args = $"--root {Quote(LevelsRoot)} --game {Quote(workspace.GameFolder)} {arguments}";
        string said;
        try
        {
            said = await Task.Run(() =>
            {
                var start = new ProcessStartInfo(exe, args)
                {
                    UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true,
                    WorkingDirectory = AppContext.BaseDirectory,
                };
                using Process process = Process.Start(start) ?? throw new IOException("it didn't start");
                Task<string> errors = process.StandardError.ReadToEndAsync();
                string output = process.StandardOutput.ReadToEnd();
                process.WaitForExit();
                return output + errors.Result;
            });
        }
        catch (Exception ex) when (ex is IOException or System.ComponentModel.Win32Exception or InvalidOperationException)
        {
            Log($"{doing}: RfaLevels.exe couldn't be run: {ex.Message}");
            return;
        }
        foreach (string line in said.Split('\n').Select(l => l.TrimEnd('\r')).Where(l => l.Trim().Length > 0)) Log("  " + line);
        BuildTree();
    }
}
