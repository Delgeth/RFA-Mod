using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using RfaFormats.Zones;
using Point = System.Windows.Point;

namespace RfaEditor;

// Working with many objects at once, and keeping a level the way you work on it:
//   picking many   Ctrl+click (view or outliner) adds an object to the picked ones or takes it away; Shift+drag
//                  in the view picks every object in the box (Ctrl too: adds them). The first picked is the one
//                  the gizmo and the inspector show; the others (and what is attached to them) move and turn with
//                  it as one group (they are carried, as attached objects are: see StartEdit), and Ctrl+D, Del,
//                  undo and redo take them all as one step. Ctrl+A picks every drawn object of the zone.
//   groups         the picked objects saved to a file (editor\groups\<name>.rfagroup beside overrides\: a zone
//                  file holding them, around where the first one was), placed in any level where the view points.
//   arranging      End drops them to the ground; Arrange lines them up on an axis or spaces them evenly.
//   hiding         H hides the picked, I shows only them (again: back), Shift+H shows every hidden object. (Whole
//                  kinds and classes are hidden with the Scene panel's eyes.)
//   locking        L locks the picked: a locked object can't be picked in the view (what is behind it is), moved,
//                  changed or deleted; Shift+L unlocks every one. Kept for the level.
//   saved views    Ctrl+1 to Ctrl+9 keep where the camera is, 1 to 9 go back there. Kept for the level.
// Locks and views are kept in editor\levels\<zone>.txt beside overrides\.
public partial class LevelEditor
{
    readonly List<ZoneObject> alsoPicked = [];          // the picked objects besides `selected`, in the order picked
    readonly HashSet<ZoneObject> lockedObjects = [];
    readonly List<TreeViewItem> tintedRows = [];
    readonly Dictionary<int, (Point3D Position, double Yaw, double Pitch)> savedViews = [];
    HashSet<ZoneObject>? isolatedHidden;                // what "show only the picked" hid, to show again
    bool keepingOthers;                                 // while picking the first of many: the others stay picked
    Point? boxFrom;
    Rectangle? boxShape;

    /// <summary>Every picked object, the first one first.</summary>
    IReadOnlyList<ZoneObject> Picked => selected == null ? [] : [selected, .. alsoPicked];

    bool IsLocked(ZoneObject obj) => lockedObjects.Contains(obj);

    /// <summary>Whether the handles may move or turn an object: one of this file's, and not locked.</summary>
    bool Movable(ZoneObject obj) => Editable(obj) && !IsLocked(obj);

    void SetUpSelection()
    {
        ObjectTree.PreviewMouseLeftButtonDown += OnTreeMouseDown;
        LoadLevelState();
    }

    // ---- Picking many --------------------------------------------------------------------------

    /// <summary>Picks these objects: the first is the one the gizmo and the inspector show, the others go with it.</summary>
    void SetPicked(ZoneObject? first, IEnumerable<ZoneObject> others)
    {
        CommitEdit();
        var list = others.Where(o => o != first && Editable(o) && !IsLocked(o) && zone.Objects.Contains(o)).Distinct().ToList();
        if (first == null && list.Count > 0)
        {
            first = list[0];
            list.RemoveAt(0);
        }
        keepingOthers = true;
        try
        {
            alsoPicked.Clear();
            alsoPicked.AddRange(list);
            if (selected != first) PickInOutliner(first);
        }
        finally { keepingOthers = false; }
        StartEdit();
        ShowSelection();
        ShowProperties();
        TintPickedRows();
    }

    /// <summary>Ctrl+click: adds an object to the picked ones, or takes it away.</summary>
    void TogglePicked(ZoneObject obj)
    {
        if (!Editable(obj)) return;
        if (selected == null) { PickInOutliner(obj); return; }
        if (IsLocked(obj) && obj != selected) { context.Log($"{Label(obj)} is locked: L unlocks it."); return; }
        if (obj == selected) SetPicked(alsoPicked.FirstOrDefault(), alsoPicked.Skip(1).ToList());
        else if (alsoPicked.Contains(obj)) SetPicked(selected, alsoPicked.Where(o => o != obj).ToList());
        else SetPicked(selected, [.. alsoPicked, obj]);
        context.Log(Picked.Count > 1 ? $"{Picked.Count} objects picked." : selected != null ? $"Picked {Described(selected)}." : "Nothing picked.");
    }

    /// <summary>Ctrl+click on an object's row in the outliner: adds it or takes it away (a plain click picks only it).</summary>
    void OnTreeMouseDown(object sender, MouseButtonEventArgs e)
    {
        if (!Keyboard.Modifiers.HasFlag(ModifierKeys.Control)) return;
        for (DependencyObject? at = e.OriginalSource as DependencyObject; at != null; at = at is Visual or Visual3D ? VisualTreeHelper.GetParent(at) : LogicalTreeHelper.GetParent(at))
        {
            if (at is System.Windows.Controls.Primitives.ToggleButton) return;  // an eye
            if (at is TreeViewItem { Tag: ZoneObject obj })
            {
                TogglePicked(obj);
                e.Handled = true;
                return;
            }
        }
    }

    /// <summary>The outliner rows of the picked objects besides the first (the first is the tree's own selected row), tinted.</summary>
    void TintPickedRows()
    {
        foreach (TreeViewItem row in tintedRows) row.ClearValue(Control.BackgroundProperty);
        tintedRows.Clear();
        if (alsoPicked.Count == 0) return;
        var tint = new SolidColorBrush(Color.FromArgb(70, 255, 200, 0));
        foreach (ZoneObject obj in alsoPicked)
            if (treeItems.TryGetValue(obj, out TreeViewItem? row))
            {
                row.Background = tint;
                tintedRows.Add(row);
            }
    }

    /// <summary>The boxes round the picked objects (the others' a little dimmer).</summary>
    Model3D? PickedBoxes()
    {
        alsoPicked.RemoveAll(o => !zone.Objects.Contains(o));  // (undone or deleted since)
        if (selected == null) return null;
        if (alsoPicked.Count == 0) return LevelScene.SelectionBox(selected);
        var group = new Model3DGroup();
        group.Children.Add(LevelScene.SelectionBox(selected));
        foreach (ZoneObject obj in alsoPicked) group.Children.Add(LevelScene.SelectionBox(obj));
        return group;
    }

    /// <summary>The objects that may be picked as many: this file's, drawn, not locked, and not the zone object itself.</summary>
    bool PickableAsMany(ZoneObject obj) =>
        Editable(obj) && Drawn(obj) && !IsLocked(obj) && names.Class(obj.ClassHash) != "obj_zone" &&
        (obj.Handle & 0xFFFF0000) != ZoneFile.EditorOnlyHandles;

    void OnPickAllDrawn(object sender, RoutedEventArgs e) => PickAllDrawn(_ => true, "drawn object");

    void OnPickAllOfClass(object sender, RoutedEventArgs e)
    {
        if (selected == null) { context.Log("Pick all of this class: pick an object first."); return; }
        uint type = selected.ClassHash;
        PickAllDrawn(o => o.ClassHash == type, names.Class(type));
    }

    /// <summary>Picks every drawn object of the zone that <paramref name="which"/> takes (only the topmost of what is attached together).</summary>
    void PickAllDrawn(Func<ZoneObject, bool> which, string what)
    {
        var all = zone.Objects.Where(o => PickableAsMany(o) && which(o)).ToList();
        var set = all.ToHashSet();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        var tops = all.Where(o => !HasPickedAncestor(o, set, byHandle)).ToList();
        if (tops.Count == 0) { context.Log($"No {what} to pick."); return; }
        ZoneObject first = selected != null && tops.Contains(selected) ? selected : tops[0];
        SetPicked(first, tops);
        context.Log($"Picked {tops.Count:N0} {what}{(tops.Count == 1 ? "" : "s")} (with what is attached to them).");
    }

    /// <summary>Whether something an object hangs from (its parent, or theirs) is among <paramref name="set"/>.</summary>
    static bool HasPickedAncestor(ZoneObject obj, HashSet<ZoneObject> set, Dictionary<uint, ZoneObject> byHandle)
    {
        uint parent = obj.Parent;
        for (int guard = 0; guard < 64 && parent != ZoneObject.None && byHandle.TryGetValue(parent, out ZoneObject? up); guard++)
        {
            if (set.Contains(up)) return true;
            parent = up.Parent;
        }
        return false;
    }

    /// <summary>The picked objects that don't hang from another picked one: those to move (what is attached goes with them).</summary>
    List<ZoneObject> PickedTops()
    {
        var set = Picked.ToHashSet();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        return Picked.Where(o => Editable(o) && !HasPickedAncestor(o, set, byHandle)).ToList();
    }

    // ---- Shift + drag: the box -----------------------------------------------------------------

    void BeginBox(Point point)
    {
        boxFrom = point;
        drag = Drag.Box;
        boxShape = new Rectangle
        {
            Stroke = new SolidColorBrush(Color.FromRgb(255, 200, 0)), StrokeThickness = 1, StrokeDashArray = new DoubleCollection { 4, 3 },
            Fill = new SolidColorBrush(Color.FromArgb(30, 255, 200, 0)),
        };
        BoxCanvas.Children.Add(boxShape);
        DragBox(point);
    }

    void DragBox(Point point)
    {
        if (boxFrom is not Point from || boxShape == null) return;
        Rect rect = new(from, point);
        Canvas.SetLeft(boxShape, rect.X);
        Canvas.SetTop(boxShape, rect.Y);
        boxShape.Width = rect.Width;
        boxShape.Height = rect.Height;
    }

    /// <summary>Picks every pickable object whose middle is in the box (Ctrl: adds them to those picked).</summary>
    void EndBox(Point point)
    {
        BoxCanvas.Children.Clear();
        boxShape = null;
        if (boxFrom is not Point from) return;
        boxFrom = null;
        Rect rect = new(from, point);
        if (rect.Width < 3 && rect.Height < 3) return;
        var inBox = zone.Objects.Where(o => PickableAsMany(o) && OnScreen(LinkEnd(o)) is Point p && rect.Contains(p)).ToList();
        var set = inBox.ToHashSet();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        var tops = inBox.Where(o => !HasPickedAncestor(o, set, byHandle)).ToList();
        if (Keyboard.Modifiers.HasFlag(ModifierKeys.Control) && selected != null)
            SetPicked(selected, [.. alsoPicked, .. tops]);
        else if (tops.Count > 0)
            SetPicked(tops[0], tops);
        else
            Select(null, focus: false);
        context.Log(Picked.Count > 0 ? $"{Picked.Count:N0} object(s) picked." : "Nothing in the box to pick.");
    }

    /// <summary>Where a point of the game's space is in the view (pixels), or null if it is behind the camera.</summary>
    Point? OnScreen(Vector3 p)
    {
        double width = ViewArea.ActualWidth, height = ViewArea.ActualHeight;
        if (width <= 0 || height <= 0) return null;
        Vector3D d = ToView(p) - camera.Position;
        double ahead = Vector3D.DotProduct(d, camera.Forward);
        if (ahead < 0.1) return null;
        double tanHalf = Math.Tan(camera.FieldOfView * Math.PI / 360);
        double x = Vector3D.DotProduct(d, camera.Right) / ahead / tanHalf;
        double y = Vector3D.DotProduct(d, camera.Up) / ahead / (tanHalf * height / width);
        return new Point((x + 1) / 2 * width, (1 - y) / 2 * height);
    }

    // ---- Duplicating and deleting many ---------------------------------------------------------

    /// <summary>Copies of every picked object (each with what makes one object with it) beside them, as one step; the copies are picked.</summary>
    void DuplicatePicked()
    {
        if (!context.Assets.IndexReady)
        {
            context.Log("The editor is still reading the game's files (to find handles the zone's other files use). Try again in a few seconds.");
            return;
        }
        CommitEdit();
        var groups = new List<IReadOnlyList<ZoneObject>>();
        var seen = new HashSet<ZoneObject>();
        foreach (ZoneObject obj in PickedTops())
        {
            IReadOnlyList<ZoneObject> group = zone.PiecesWith(obj);
            if (group.Any(seen.Contains)) continue;
            groups.Add(group);
            seen.UnionWith(group);
        }
        if (groups.Count == 0) return;
        Vector3 by = Beside(groups.SelectMany(g => g).ToList());
        foreach (var group in groups)
            if (!CanPlaceAt(group[0].Placement.Position + by, $"A copy of {Label(group[0])}")) return;
        var copies = new List<ZoneObject>();
        var copyOf = new Dictionary<ZoneObject, ZoneObject>();
        try
        {
            foreach (var group in groups)
            {
                IReadOnlyList<ZoneObject> made = zone.AddCopies(group, TakenHandles(), by);
                copies.AddRange(made);
                for (int i = 0; i < group.Count; i++) copyOf[group[i]] = made[i];
            }
        }
        catch (InvalidOperationException ex)
        {
            if (copies.Count > 0) zone.Remove(copies);
            MessageBox.Show($"Couldn't copy the picked objects: {ex.Message}.", "Level editor", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        foreach (ZoneObject copy in copies) scene?.Add(copy);
        RemovedObjects? removed = null;
        var all = copies.ToList();
        Record(new Change(all[0], $"Duplicate ({groups.Count})",
            Undo: () => { removed = zone.Remove(all); foreach (ZoneObject copy in all) scene?.Remove(copy); },
            Redo: () => { if (removed != null) zone.PutBack(removed); foreach (ZoneObject copy in all) scene?.Add(copy); },
            AddsOrRemoves: true));
        ObjectsChanged();
        var picked = Picked.Select(o => copyOf.GetValueOrDefault(o)).OfType<ZoneObject>().ToList();
        SetPicked(picked.FirstOrDefault(), picked);
        context.Log($"Duplicate: {groups.Count} object(s) copied beside the originals ({all.Count} with what is joined to them), as one step to undo.");
    }

    /// <summary>Deletes every picked object with what is attached to it, as one step; refused, saying what, if something else names one of them.</summary>
    void DeletePicked()
    {
        var picked = PickedTops();
        if (picked.Any(IsLocked)) { context.Log("Some of the picked objects are locked: L unlocks them (Shift+L every one)."); return; }
        CommitEdit();
        var going = new List<ZoneObject>();
        var seen = new HashSet<ZoneObject>();
        foreach (ZoneObject top in picked)
            foreach (ZoneObject obj in zone.WithAttached(top))
                if (seen.Add(obj)) going.Add(obj);
        if (going.Count == 0) return;
        List<string> namedBy = WhatNames(going);
        if (namedBy.Count > 0)
        {
            MessageBox.Show("The picked objects can't be deleted: other things name some of them (or what is attached to them), " +
                            "and would be left pointing at nothing:\n\n" +
                            string.Join("\n", namedBy.Take(8).Select(n => "•  " + n)) + (namedBy.Count > 8 ? $"\n…and {namedBy.Count - 8} more" : "") +
                            "\n\nCtrl+click takes those out of the picked ones.",
                            "Level editor", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        RemovedObjects removed = zone.Remove(going);
        foreach (ZoneObject gone in going) scene?.Remove(gone);
        Record(new Change(going[0], $"Delete ({picked.Count})",
            Undo: () => { zone.PutBack(removed); foreach (ZoneObject gone in going) scene?.Add(gone); },
            Redo: () => { removed = zone.Remove(going); foreach (ZoneObject gone in going) scene?.Remove(gone); }, AddsOrRemoves: true));
        Select(null, focus: false);
        ObjectsChanged();
        context.Log($"Deleted {picked.Count} object(s) ({going.Count} with what is attached to them), as one step to undo.");
    }

    // ---- Arranging -----------------------------------------------------------------------------

    /// <summary>Moves objects (each with what is attached to it) by their own amounts, as one step to undo.</summary>
    void MoveEach(IReadOnlyDictionary<ZoneObject, Vector3> moves, string what)
    {
        CommitEdit();
        var before = new Dictionary<ZoneObject, byte[]>();
        var touched = new List<ZoneObject>();
        foreach ((ZoneObject top, Vector3 by) in moves)
        {
            if (by.LengthSquared() < 1e-8f) continue;
            foreach (ZoneObject obj in zone.WithAttached(top))
            {
                if (before.ContainsKey(obj)) continue;
                before[obj] = obj.Snapshot();
                touched.Add(obj);
                obj.MoveTo(obj.Placement.Position + by);
            }
        }
        if (touched.Count == 0)
        {
            context.Log($"{what}: nothing needed to move.");
            return;
        }
        var after = touched.ToDictionary(o => o, o => o.Snapshot());
        foreach (ZoneObject obj in touched) scene?.Place(obj);
        Record(new Change(touched[0], what,
            Undo: () => { foreach (ZoneObject obj in touched) obj.Restore(before[obj]); },
            Redo: () => { foreach (ZoneObject obj in touched) obj.Restore(after[obj]); },
            Others: touched.Skip(1).ToList()));
        RefreshHelpers();
        StartEdit();
        ShowSelection();
        ShowObjectTitle();
        transform?.Refresh();
        context.Log($"{what}: {moves.Count(m => m.Value.LengthSquared() >= 1e-8f)} object(s) moved, as one step to undo.");
    }

    /// <summary>The picked objects that may be arranged (this file's, unlocked, topmost); says so if there are too few.</summary>
    List<ZoneObject>? ToArrange(string what, int least)
    {
        var tops = PickedTops().Where(o => !IsLocked(o)).ToList();
        if (tops.Count >= least) return tops;
        context.Log(least > 1 ? $"{what}: pick {least} or more objects (Ctrl+click, or Shift+drag a box)." : $"{what}: pick an object first.");
        return null;
    }

    void OnDropToGround(object sender, RoutedEventArgs e) => DropToGround();

    /// <summary>Sets each picked object down on what is under it (the ground or level geometry): its box's bottom on it.</summary>
    void DropToGround()
    {
        if (ToArrange("Drop to the ground", 1) is not { } tops) return;
        var moves = new Dictionary<ZoneObject, Vector3>();
        int missed = 0;
        foreach (ZoneObject obj in tops)
        {
            Vector3 min = obj.BoundsMin, max = obj.BoundsMax, middle = (min + max) / 2;
            // From just above its top down; if nothing is there (it is under the ground), from high above.
            double? ground = SurfaceBelow(middle.X, middle.Z, max.Y + 0.5f) ?? SurfaceBelow(middle.X, middle.Z, max.Y + 2000f);
            if (ground is not double y) { missed++; continue; }
            moves[obj] = new Vector3(0, (float)y - min.Y, 0);
        }
        if (missed > 0)
            context.Log($"Drop to the ground: nothing under {missed} of them (the ground and level geometry are what is looked at, while drawn).");
        if (moves.Count > 0) MoveEach(moves, "Drop to the ground");
    }

    /// <summary>The height of the first surface (ground or level geometry, as drawn) straight down from a point, or null.</summary>
    double? SurfaceBelow(float x, float z, float top)
    {
        var ray = new RayHitTestParameters(new Point3D(x, top, -z), new Vector3D(0, -1, 0));
        double? nearest = null;
        foreach (ModelVisual3D part in new[] { terrainContent, geometryContent })
            if (part.Content != null)
                VisualTreeHelper.HitTest(part, null, result =>
                {
                    if (result is RayMeshGeometry3DHitTestResult hit && (nearest == null || hit.DistanceToRayOrigin < nearest))
                        nearest = hit.DistanceToRayOrigin;
                    return HitTestResultBehavior.Continue;
                }, ray);
        return nearest is double distance ? top - distance : null;
    }

    static float Along(Vector3 v, string axis) => axis switch { "X" => v.X, "Y" => v.Y, _ => v.Z };

    static Vector3 OnAxis(string axis, float amount) => axis switch
    {
        "X" => new Vector3(amount, 0, 0),
        "Y" => new Vector3(0, amount, 0),
        _ => new Vector3(0, 0, amount),
    };

    /// <summary>Lines the picked objects up on an axis: each gets the first picked one's X, height or Z.</summary>
    void OnAlign(object sender, RoutedEventArgs e)
    {
        string axis = (string)((FrameworkElement)sender).Tag;
        if (ToArrange($"Line up on {axis}", 2) is not { } tops || selected == null) return;
        float target = Along(selected.Placement.Position, axis);
        MoveEach(tops.ToDictionary(o => o, o => OnAxis(axis, target - Along(o.Placement.Position, axis))), $"Line up on {axis}");
    }

    /// <summary>Spaces the picked objects evenly: the two furthest apart stay, the others go evenly between them (on an axis, or on the line).</summary>
    void OnDistribute(object sender, RoutedEventArgs e)
    {
        string how = (string)((FrameworkElement)sender).Tag;
        if (ToArrange("Space evenly", 3) is not { } tops) return;
        var moves = new Dictionary<ZoneObject, Vector3>();
        if (how == "Line")
        {
            // The two furthest apart are the line's ends; the others in order along it.
            (ZoneObject a, ZoneObject b) = (tops[0], tops[1]);
            float most = -1;
            foreach (ZoneObject p in tops)
                foreach (ZoneObject q in tops)
                    if (Vector3.DistanceSquared(p.Placement.Position, q.Placement.Position) is float d && d > most) (most, a, b) = (d, p, q);
            Vector3 start = a.Placement.Position, end = b.Placement.Position, line = end - start;
            if (line.LengthSquared() < 1e-6f) return;
            var order = tops.OrderBy(o => Vector3.Dot(o.Placement.Position - start, line)).ToList();
            for (int i = 0; i < order.Count; i++)
                moves[order[i]] = start + line * (i / (float)(order.Count - 1)) - order[i].Placement.Position;
        }
        else
        {
            var order = tops.OrderBy(o => Along(o.Placement.Position, how)).ToList();
            float first = Along(order[0].Placement.Position, how), last = Along(order[^1].Placement.Position, how);
            for (int i = 0; i < order.Count; i++)
                moves[order[i]] = OnAxis(how, first + (last - first) * i / (order.Count - 1) - Along(order[i].Placement.Position, how));
        }
        MoveEach(moves, how == "Line" ? "Space evenly along the line" : $"Space evenly along {how}");
    }

    // ---- Hiding and locking --------------------------------------------------------------------

    void OnHidePicked(object sender, RoutedEventArgs e) => HidePicked();
    void OnIsolatePicked(object sender, RoutedEventArgs e) => IsolatePicked();
    void OnShowAllHidden(object sender, RoutedEventArgs e) => ShowAllHidden();
    void OnLockPicked(object sender, RoutedEventArgs e) => LockPicked();
    void OnUnlockAll(object sender, RoutedEventArgs e) => UnlockAll();

    /// <summary>After objects were hidden or shown one by one: the outliner's eyes and the view.</summary>
    void HiddenObjectsChanged()
    {
        foreach ((ZoneObject obj, var eye) in objectEyes) eye.IsChecked = !hiddenObjects.Contains(obj);
        ShowKinds();
    }

    void HidePicked()
    {
        var picked = Picked.SelectMany(o => zone.WithAttached(o)).Distinct().ToList();
        if (picked.Count == 0) { context.Log("Hide: pick something first."); return; }
        foreach (ZoneObject obj in picked) hiddenObjects.Add(obj);
        Select(null, focus: false);
        HiddenObjectsChanged();
        context.Log($"Hid {picked.Count} object(s). Shift+H shows every hidden object.");
    }

    /// <summary>Shows only the picked objects (and what is attached to them): every other object of the zone hidden; again, shown again.</summary>
    void IsolatePicked()
    {
        if (isolatedHidden != null)
        {
            foreach (ZoneObject obj in isolatedHidden) hiddenObjects.Remove(obj);
            isolatedHidden = null;
            HiddenObjectsChanged();
            context.Log("Every object shown again (as before showing only the picked).");
            return;
        }
        if (selected == null) { context.Log("Show only the picked: pick something first."); return; }
        var keep = Picked.SelectMany(o => zone.WithAttached(o)).ToHashSet();
        isolatedHidden = zone.Objects.Where(o => !keep.Contains(o) && hiddenObjects.Add(o)).ToHashSet();
        HiddenObjectsChanged();
        context.Log($"Showing only the {Picked.Count} picked object(s); I again shows the others.");
    }

    void ShowAllHidden()
    {
        int count = hiddenObjects.Count;
        hiddenObjects.Clear();
        isolatedHidden = null;
        HiddenObjectsChanged();
        context.Log(count > 0 ? $"Showing the {count} hidden object(s) again." : "No object was hidden one by one (kinds are hidden with the Scene panel's eyes).");
    }

    /// <summary>Locks the picked objects (or unlocks them, if they all are).</summary>
    void LockPicked()
    {
        var picked = Picked.Where(Editable).ToList();
        if (picked.Count == 0) { context.Log("Lock: pick something first (a locked object is picked in the outliner)."); return; }
        bool unlock = picked.All(IsLocked);
        foreach (ZoneObject obj in picked)
            if (unlock) lockedObjects.Remove(obj);
            else lockedObjects.Add(obj);
        SaveLevelState();
        BuildObjectTree(FilterBox.Text.Trim());
        if (unlock) ShowProperties();
        else Select(null, focus: false);
        context.Log(unlock ? $"Unlocked {picked.Count} object(s)." : $"Locked {picked.Count} object(s): they can't be picked in the view, moved or changed. L on one picked in the outliner unlocks it; Shift+L unlocks every one.");
    }

    void UnlockAll()
    {
        int count = lockedObjects.Count;
        lockedObjects.Clear();
        SaveLevelState();
        BuildObjectTree(FilterBox.Text.Trim());
        ShowProperties();
        ShowGizmo();
        context.Log(count > 0 ? $"Unlocked every object ({count})." : "No object was locked.");
    }

    // ---- Saved views ---------------------------------------------------------------------------

    void SaveView(int number)
    {
        savedViews[number] = (camera.Position, camera.Yaw, camera.Pitch);
        SaveLevelState();
        context.Log($"View {number} kept: {number} goes back to it.");
    }

    void GoToView(int number)
    {
        if (!savedViews.TryGetValue(number, out var view))
        {
            context.Log($"No view {number} yet: Ctrl+{number} keeps where the camera is.");
            return;
        }
        if (FollowGameBox.IsChecked == true) FollowGameBox.IsChecked = false;  // (not following the game's camera any more)
        camera.Position = view.Position;
        camera.Yaw = view.Yaw;
        camera.Pitch = view.Pitch;
        UpdateCamera();
    }

    void OnViewsMenuOpened(object sender, RoutedEventArgs e)
    {
        ViewsMenu.Items.Clear();
        for (int n = 1; n <= 9; n++)
        {
            int number = n;
            bool kept = savedViews.TryGetValue(number, out var view);
            var go = new MenuItem
            {
                Header = kept ? $"View {number}  ({view.Position.X:0}, {view.Position.Y:0}, {-view.Position.Z:0})" : $"View {number}  (none)",
                InputGestureText = number.ToString(), IsEnabled = kept,
            };
            go.Click += (_, _) => GoToView(number);
            ViewsMenu.Items.Add(go);
        }
        ViewsMenu.Items.Add(new Separator());
        var keep = new MenuItem { Header = "Keep this view as...", ToolTip = "Ctrl+1 to Ctrl+9 do it from the keyboard" };
        for (int n = 1; n <= 9; n++)
        {
            int number = n;
            var item = new MenuItem { Header = $"View {number}", InputGestureText = $"Ctrl+{number}" };
            item.Click += (_, _) => SaveView(number);
            keep.Items.Add(item);
        }
        ViewsMenu.Items.Add(keep);
    }

    // ---- Keys ----------------------------------------------------------------------------------

    /// <summary>This file's keys (from OnKey, when no other took the key). True if it was one.</summary>
    bool SelectionKey(Key key, bool control, bool shift)
    {
        int digit = key is >= Key.D1 and <= Key.D9 ? key - Key.D0 : key is >= Key.NumPad1 and <= Key.NumPad9 ? key - Key.NumPad0 : 0;
        if (digit > 0)
        {
            if (control) SaveView(digit);
            else GoToView(digit);
            return true;
        }
        switch (key)
        {
            case Key.A when control: PickAllDrawn(_ => true, "drawn object"); return true;
            case Key.H when shift: ShowAllHidden(); return true;
            case Key.H: HidePicked(); return true;
            case Key.I: IsolatePicked(); return true;
            case Key.L when shift: UnlockAll(); return true;
            case Key.L: LockPicked(); return true;
            case Key.End: DropToGround(); return true;
            default: return false;
        }
    }

    // ---- Kept for the level --------------------------------------------------------------------

    string LevelStatePath => System.IO.Path.Combine(Workspace.ModFolder, "editor", "levels",
                                                    System.IO.Path.GetFileNameWithoutExtension(zoneName) + ".txt");

    /// <summary>The level's locks and saved views, as last left (lines "lock <handle>" and "view <n> <x> <y> <z> <yaw> <pitch>").</summary>
    void LoadLevelState()
    {
        try
        {
            if (!File.Exists(LevelStatePath)) return;
            var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
            var number = System.Globalization.CultureInfo.InvariantCulture;
            foreach (string line in File.ReadAllLines(LevelStatePath))
            {
                string[] parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length == 2 && parts[0] == "lock" && uint.TryParse(parts[1], System.Globalization.NumberStyles.HexNumber, number, out uint handle)
                    && byHandle.TryGetValue(handle, out ZoneObject? obj))
                    lockedObjects.Add(obj);
                else if (parts.Length == 7 && parts[0] == "view" && int.TryParse(parts[1], out int n) && n is >= 1 and <= 9)
                {
                    double[] v = parts.Skip(2).Select(p => double.TryParse(p, System.Globalization.NumberStyles.Float, number, out double d) ? d : double.NaN).ToArray();
                    if (v.All(double.IsFinite)) savedViews[n] = (new Point3D(v[0], v[1], v[2]), v[3], v[4]);
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { context.Log("The level's locks and saved views couldn't be read: " + ex.Message); }
    }

    void SaveLevelState()
    {
        try
        {
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(LevelStatePath)!);
            var number = System.Globalization.CultureInfo.InvariantCulture;
            var lines = new List<string> { "# The level editor's locks and saved views for this level (Arrange > Lock, View > Saved views)." };
            lines.AddRange(lockedObjects.Where(o => zone.Objects.Contains(o)).Select(o => $"lock {o.Handle:X8}"));
            lines.AddRange(savedViews.OrderBy(v => v.Key).Select(v => string.Format(number, "view {0} {1:R} {2:R} {3:R} {4:R} {5:R}",
                v.Key, v.Value.Position.X, v.Value.Position.Y, v.Value.Position.Z, v.Value.Yaw, v.Value.Pitch)));
            File.WriteAllLines(LevelStatePath, lines);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { context.Log("The level's locks and saved views couldn't be kept: " + ex.Message); }
    }
}
