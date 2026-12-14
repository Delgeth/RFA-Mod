using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Zones;

namespace RfaEditor;

// Groups: picked objects kept in a file, to place again in any level (Edit > Save the picked as a group,
// Edit > Place a group). A group is a zone file (editor\groups\<name>.rfagroup beside overrides\) holding
// the objects, with what is attached to them and the pieces making one breakable object with them, and the
// destruction links between them, around where the first picked one was (0, 0, 0 there). Placing one copies
// its objects into the zone (new handles, and every handle they name of one another changed to the copies'),
// where the middle of the view points, as one step to undo, and picks them; the chunks they name that this
// level's world hasn't are brought in on saving, as for Add.
public partial class LevelEditor
{
    const string GroupExtension = ".rfagroup";

    string GroupsFolder => System.IO.Path.Combine(Workspace.ModFolder, "editor", "groups");

    async void OnSaveGroup(object sender, RoutedEventArgs e)
    {
        CommitEdit();
        var tops = PickedTops();
        if (tops.Count == 0) { context.Log("Save as a group: pick the objects first (Ctrl+click, or Shift+drag a box)."); return; }
        ZoneObject first = selected ?? tops[0];
        var nameBox = new TextBox { Text = Label(first).TrimStart('#').Replace("[mission] ", ""), MinWidth = 320, Margin = new Thickness(0, 8, 0, 0) };
        var panel = new StackPanel();
        panel.Children.Add(new TextBlock
        {
            Text = $"A name for the group of {tops.Count} picked object(s) (what is attached to them comes too). It can be placed in any level, " +
                   "from Edit > Place a group.",
            TextWrapping = TextWrapping.Wrap, MaxWidth = 420,
        });
        panel.Children.Add(nameBox);
        nameBox.Loaded += (_, _) => { nameBox.Focus(); nameBox.SelectAll(); };
        Wpf.Ui.Controls.MessageBoxResult answer;
        try
        {
            answer = await new Wpf.Ui.Controls.MessageBox
            {
                Title = "Save as a group", Content = panel, PrimaryButtonText = "Save", CloseButtonText = "Cancel", MaxWidth = 520,
            }.ShowDialogAsync();
        }
        catch (Exception ex)
        {
            context.Log("The group couldn't be named: " + ex.Message);
            return;
        }
        if (answer != Wpf.Ui.Controls.MessageBoxResult.Primary) return;
        string name = string.Concat(nameBox.Text.Trim().Select(c => System.IO.Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        if (name.Length == 0) return;
        string path = System.IO.Path.Combine(GroupsFolder, name + GroupExtension);
        if (File.Exists(path) && MessageBox.Show($"There is a group called {name} already. Replace it?", "Save as a group",
                                                 MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes)
            return;
        SaveGroup(tops, first.Placement.Position, path, name);
    }

    /// <summary>Writes the objects (with what goes with them) as a group file, around <paramref name="pivot"/>.</summary>
    void SaveGroup(List<ZoneObject> tops, Vector3 pivot, string path, string name)
    {
        // Everything that goes with them: what is attached, and the pieces of one breakable object.
        var keep = new HashSet<ZoneObject>();
        foreach (ZoneObject top in tops)
            foreach (ZoneObject piece in zone.PiecesWith(top))
                foreach (ZoneObject obj in zone.WithAttached(piece))
                    keep.Add(obj);
        // Not the level geometry's pieces the editor shows as objects (they are the stitch list's, not the zone's).
        int geometry = keep.RemoveWhere(o => (o.Handle & 0xFFFF0000) == ZoneFile.EditorOnlyHandles);
        if (keep.Count == 0) { context.Log($"The group {name} wasn't saved: level geometry pieces can't go in a group (only the zone's objects can)."); return; }
        // The zone as it is, every other object taken out (with their destruction links), moved round the pivot.
        ZoneFile group;
        try
        {
            group = ZoneFile.Read(zone.ToBytes());
            var indexOf = zone.Objects.Select((o, i) => (o, i)).ToDictionary(p => p.o, p => p.i);
            var copyOf = keep.ToDictionary(o => group.Objects[indexOf[o]], o => o);
            group.Remove(group.Objects.Where(o => !copyOf.ContainsKey(o)).ToList());
            foreach (ZoneObject obj in group.Objects) obj.MoveTo(obj.Placement.Position - pivot);
            Directory.CreateDirectory(GroupsFolder);
            File.WriteAllBytes(path, group.ToBytes());
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or InvalidDataException or KeyNotFoundException)
        {
            context.Log($"The group {name} couldn't be saved: {ex.Message}");
            return;
        }
        // What they name outside the group won't be there where it is placed.
        int outside = Links().Count(l => keep.Contains(l.From) && !keep.Contains(l.To));
        context.Log($"Saved the group {name}: {group.Objects.Count} object(s) ({string.Join(", ", group.Objects.GroupBy(o => names.Class(o.ClassHash)).Select(g => $"{g.Count()} {g.Key}"))}), " +
                    $"in {Workspace.RelativeToMod(path)}. Edit > Place a group puts it where the view points, in any level." +
                    (geometry > 0 ? $" {geometry} level geometry piece(s) were left out (they are the stitch list's, not the zone's)." : "") +
                    (outside > 0 ? $" {outside} link(s) from them name objects outside the group: placed elsewhere, those will name nothing." : ""));
    }

    void OnPlaceGroupMenuOpened(object sender, RoutedEventArgs e)
    {
        PlaceGroupMenu.Items.Clear();
        string[] files = Directory.Exists(GroupsFolder) ? Directory.GetFiles(GroupsFolder, "*" + GroupExtension) : [];
        foreach (string file in files.OrderBy(f => f, StringComparer.OrdinalIgnoreCase))
        {
            string path = file;
            var item = new MenuItem { Header = System.IO.Path.GetFileNameWithoutExtension(file).Replace("_", "__") };
            item.Click += (_, _) => PlaceGroup(path);
            PlaceGroupMenu.Items.Add(item);
        }
        if (files.Length == 0) PlaceGroupMenu.Items.Add(new MenuItem { Header = "(none yet: Save the picked as a group first)", IsEnabled = false });
        PlaceGroupMenu.Items.Add(new Separator());
        var open = new MenuItem { Header = "Open the groups folder" };
        open.Click += (_, _) =>
        {
            Directory.CreateDirectory(GroupsFolder);
            try { System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(GroupsFolder) { UseShellExecute = true }); }
            catch (Exception ex) { context.Log("The groups folder couldn't be opened: " + ex.Message); }
        };
        PlaceGroupMenu.Items.Add(open);
    }

    /// <summary>Places a saved group where the middle of the view points, as one step to undo, and picks its objects.</summary>
    void PlaceGroup(string path)
    {
        string name = System.IO.Path.GetFileNameWithoutExtension(path);
        if (!context.Assets.IndexReady)
        {
            context.Log("The editor is still reading the game's files (to find handles the zone's other files use). Try again in a few seconds.");
            return;
        }
        ZoneFile from;
        try { from = ZoneFile.Read(File.ReadAllBytes(path)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            context.Log($"The group {name} couldn't be read: {ex.Message}");
            return;
        }
        if (from.Objects.Count == 0) { context.Log($"The group {name} has no objects."); return; }
        Vector3 at = PointAhead();
        if (!CanPlaceAt(at, $"The group {name}")) return;
        CommitEdit();
        // The topmost first (a copy's parent is set from those before it in the list).
        var byHandle = from.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        var order = new List<ZoneObject>();
        var listed = new HashSet<ZoneObject>();
        foreach (ZoneObject top in from.Objects.Where(o => o.Parent == ZoneObject.None || !byHandle.ContainsKey(o.Parent)))
            foreach (ZoneObject obj in from.WithAttached(top))
                if (listed.Add(obj)) order.Add(obj);
        foreach (ZoneObject obj in from.Objects) if (listed.Add(obj)) order.Add(obj);  // (any in a loop of parents)
        IReadOnlyList<ZoneObject> copies;
        try { copies = zone.AddCopiesFrom(from, order, TakenHandles(), at); }
        catch (InvalidOperationException ex)
        {
            MessageBox.Show($"Couldn't place the group {name}: {ex.Message}.", "Level editor", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        int renamed = RenameHandles(copies, order.Select(o => o.Handle).Zip(copies.Select(c => c.Handle)).GroupBy(p => p.First).ToDictionary(g => g.Key, g => g.First().Second));
        foreach (ZoneObject copy in copies) scene?.Add(copy);
        RemovedObjects? removed = null;
        var all = copies.ToList();
        Record(new Change(all[0], $"Place {name}",
            Undo: () => { removed = zone.Remove(all); foreach (ZoneObject copy in all) scene?.Remove(copy); },
            Redo: () => { if (removed != null) zone.PutBack(removed); foreach (ZoneObject copy in all) scene?.Add(copy); },
            AddsOrRemoves: true));
        ObjectsChanged();
        var needs = new List<string>();
        NoteChunksToBring(all, ChunkContainer()?.Container ?? zoneName, needs);
        // The topmost copies picked (what is attached goes with them when moved).
        var copySet = all.ToHashSet();
        var copyByHandle = all.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        var tops = all.Where(c => !HasPickedAncestor(c, copySet, copyByHandle)).ToList();
        SetPicked(tops.FirstOrDefault(), tops);
        context.Log($"Placed the group {name} where the view points: {all.Count} object(s); {renamed} handle(s) in their links and data changed to the copies'." +
                    (needs.Count > 0 ? $" Brought in on saving: {string.Join(", ", needs)}." : ""));
    }
}
