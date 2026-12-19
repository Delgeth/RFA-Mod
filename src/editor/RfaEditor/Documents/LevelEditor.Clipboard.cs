using System.Numerics;
using System.Windows;
using RfaFormats.Zones;

namespace RfaEditor;

// Copy and paste of objects, between levels (or within one): Edit > Copy (Ctrl+C) keeps the picked objects, each with
// what makes one object with it (what it hangs from and what hangs from it, the pieces joined to it: as Duplicate);
// Edit > Paste (Ctrl+V) puts them into the level open now where the middle of the view points, and Paste in place
// (Ctrl+Alt+V) where they were (in the same level, beside them). The copies get new handles of this zone's, and every
// handle the copied objects name of each other (their links, a rig's children, a logic handler's script) is changed to
// the copies'. Their models this level's world hasn't (a building from another level) are brought in on saving.
public partial class LevelEditor
{
    /// <summary>What was copied: a copy of the zone it came from (so later changes there don't change it), and the groups' handles.</summary>
    sealed record CopiedObjects(string Zone, ZoneFile From, List<List<uint>> Groups, Vector3 Anchor, int Count, string Summary);

    /// <summary>Shared by every level open: copy in one tab, paste in another.</summary>
    static CopiedObjects? copiedObjects;

    void OnCopyObjectsClicked(object sender, RoutedEventArgs e) => CopyObjects();
    void OnPasteObjectsClicked(object sender, RoutedEventArgs e) => PasteObjects(inPlace: false);
    void OnPasteObjectsInPlaceClicked(object sender, RoutedEventArgs e) => PasteObjects(inPlace: true);

    void CopyObjects()
    {
        List<ZoneObject> tops = PickedTops();
        if (tops.Count == 0)
        {
            context.Log(selected != null && !Editable(selected)
                ? "Copy: the picked object is another file's (drawn with this zone): copy it in its own tab."
                : "Copy: pick one or more objects first.");
            return;
        }
        CommitEdit();
        var groups = new List<List<uint>>();
        var seen = new HashSet<uint>();
        foreach (ZoneObject top in tops)
        {
            List<uint> group = zone.PiecesWith(top).Select(o => o.Handle).ToList();
            if (group.Any(seen.Contains)) continue;
            groups.Add(group);
            seen.UnionWith(group);
        }
        // A copy of the zone as it is now: later changes to it (or the tab closing) don't change what is pasted.
        ZoneFile from = ZoneFile.Read(zone.ToBytes());
        var byHandle = from.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        int count = groups.Sum(g => g.Count);
        string summary = string.Join(", ", groups.SelectMany(g => g).Where(byHandle.ContainsKey).GroupBy(h => names.Class(byHandle[h].ClassHash)).Select(g => $"{g.Count()} {g.Key}"));
        copiedObjects = new CopiedObjects(zoneName, from, groups, byHandle[groups[0][0]].Placement.Position, count, summary);
        context.Log($"Copy: {count} object(s) of {zoneName} ({summary}). Paste them into this level or another: Ctrl+V where the view points, Ctrl+Alt+V where they were.");
        UpdateCopyButtons();
    }

    void PasteObjects(bool inPlace)
    {
        if (copiedObjects is not { } copied)
        {
            context.Log("Paste: copy objects first (pick them, then Ctrl+C), in this level or another.");
            return;
        }
        if (!context.Assets.IndexReady)
        {
            context.Log("The editor is still reading the game's files (to find handles the zone's other files use). Try again in a few seconds.");
            return;
        }
        CommitEdit();
        var byHandle = copied.From.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        var groups = copied.Groups.Select(g => (IReadOnlyList<ZoneObject>)g.Where(byHandle.ContainsKey).Select(h => byHandle[h]).ToList()).Where(g => g.Count > 0).ToList();
        if (groups.Count == 0) return;
        bool sameZone = copied.Zone.Equals(zoneName, StringComparison.OrdinalIgnoreCase);
        // Where they go: the first group's top where the view points, the others as far from it as they were. In
        // place in the level they came from, beside the originals (copies inside them would fly apart, or blow up).
        Vector3 by = !inPlace ? PointAhead() - copied.Anchor
                     : sameZone ? Beside(groups.SelectMany(g => g).Select(o => zone.Objects.FirstOrDefault(z => z.Handle == o.Handle) ?? o).ToList())
                     : Vector3.Zero;
        foreach (IReadOnlyList<ZoneObject> group in groups)
            if (!CanPlaceAt(group[0].Placement.Position + by, $"A copy of {Label(group[0])}")) return;
        var copies = new List<ZoneObject>();
        var map = new Dictionary<uint, uint>();
        try
        {
            foreach (IReadOnlyList<ZoneObject> group in groups)
            {
                IReadOnlyList<ZoneObject> made = zone.AddCopiesFrom(copied.From, group, TakenHandles().Concat(copies.Select(c => c.Handle)), by);
                copies.AddRange(made);
                for (int i = 0; i < group.Count; i++) map[group[i].Handle] = made[i].Handle;
            }
        }
        catch (InvalidOperationException ex)
        {
            if (copies.Count > 0) zone.Remove(copies);
            MessageBox.Show($"Couldn't paste the copied objects: {ex.Message}.", "Level editor", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        int renamed = RenameHandles(copies, map);
        int outside = NamesOutside(copies, map, byHandle);
        foreach (ZoneObject copy in copies) scene?.Add(copy);
        RemovedObjects? removed = null;
        var all = copies.ToList();
        Record(new Change(all[0], $"Paste ({all.Count})",
            Undo: () => { removed = zone.Remove(all); foreach (ZoneObject copy in all) scene?.Remove(copy); },
            Redo: () => { if (removed != null) zone.PutBack(removed); foreach (ZoneObject copy in all) scene?.Add(copy); },
            AddsOrRemoves: true));
        ObjectsChanged();
        // Their models this zone's world hasn't (a building from another level): brought in on saving.
        var needs = new List<string>();
        if (!sameZone) NoteChunksToBring(copies, ChunkContainer()?.Container ?? zoneName, needs);
        PickInOutliner(copies[0]);
        Vector3 where = copies[0].Placement.Position;
        context.Log($"Paste: {all.Count} object(s) from {copied.Zone} ({copied.Summary}), " +
                    (inPlace ? sameZone ? "beside the originals" : "where they were" : "where the view points") + $", at {where.X:0.#}, {where.Y:0.#}, {where.Z:0.#}; " +
                    $"{renamed} handle(s) in their links and data changed to the copies'." +
                    (outside > 0 ? $" {outside} handle(s) name objects of {copied.Zone} that weren't copied (a script's target, say): check them." : "") +
                    (needs.Count > 0 ? $" Brought in on saving: {string.Join(", ", needs)}." : ""));
    }

    /// <summary>
    /// How many handles the copies name (in their lists, and in 4-byte values, as <see cref="RenameHandles"/> looks) that are
    /// other objects of the zone they came from, not copied: they point at nothing, or at something else, in this zone.
    /// </summary>
    static int NamesOutside(IEnumerable<ZoneObject> copies, Dictionary<uint, uint> map, Dictionary<uint, ZoneObject> from)
    {
        int outside = 0;
        foreach (ZoneObject copy in copies)
            foreach (ZoneProperty property in copy.Properties)
            {
                if (!(property.Type == ZoneProperty.ListType || property.Type == ZoneProperty.ValueType && property.Size == 4)) continue;
                byte[] value = property.Value;
                for (int i = 0; i + 4 <= value.Length; i += 4)
                {
                    uint named = BitConverter.ToUInt32(value, i);
                    if (named != ZoneObject.None && from.ContainsKey(named) && !map.ContainsKey(named)) outside++;
                }
            }
        return outside;
    }

    void UpdateCopyButtons()
    {
        CopyObjectsButton.IsEnabled = selected != null;
        PasteObjectsButton.ToolTip = copiedObjects is { } c
            ? $"Paste the {c.Count} object(s) copied from {c.Zone} ({c.Summary}) where the middle of the view points"
            : "Paste: copy objects first (Ctrl+C), in this level or another";
    }
}
