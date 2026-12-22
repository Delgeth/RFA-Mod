using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using RfaFormats.Zones;

namespace RfaEditor;

// The Add list's sections: tabs above the list (All, Recent, This level, Chunks, Game's sets, New), the ones added
// lately, and the schema's classes no level uses kept out of the way until asked for (or searched for).
public partial class LevelEditor
{
    enum AddSection { All, Recent, ThisLevel, Chunks, GameSets, New }

    static readonly (AddSection Section, string Title, string Tip)[] AddSections =
    [
        (AddSection.All, "All", "Everything: what you added lately, this level's objects, the game's chunks, new objects and the game's sets"),
        (AddSection.Recent, "Recent", "What you added lately (in this run of the editor), newest first"),
        (AddSection.ThisLevel, "This level", "A copy of one of this file's objects (its model is already in the zone), and the invisible wall"),
        (AddSection.Chunks, "Chunks", "Any of the game's buildings, props and level geometry pieces, by type, category, setting and pack"),
        (AddSection.GameSets, "Game's sets", "Copies of the game's own logic handlers, roads, splines, animated rigs, monoliths and tentacles, with what hangs from them"),
        (AddSection.New, "New object", "A new object of a class from the game's schema, with its defaults"),
    ];

    /// <summary>Which section the list shows (kept between levels and openings).</summary>
    static AddSection addSection = AddSection.All;

    /// <summary>What was added lately, newest first: copies of objects, schema classes, chunks, pieces, the game's sets.</summary>
    static readonly List<object> recentAdds = [];
    const int MostRecentAdds = 15;

    /// <summary>Whether the schema's classes none of the game's levels use are listed (they always are when searching).</summary>
    static bool showUnusedClasses;

    sealed record ShowUnusedChoice;

    /// <summary>The tabs above the list, the shown one marked.</summary>
    void ShowAddTabs()
    {
        AddTabs.Children.Clear();
        foreach (var (section, title, tip) in AddSections)
        {
            int count = section == AddSection.Recent ? recentAdds.Count(StillAddable) : -1;
            var tab = new ToggleButton
            {
                Content = count > 0 ? $"{title} {count}" : title,
                IsChecked = section == addSection,
                Padding = new Thickness(8, 2, 8, 2), Margin = new Thickness(0, 0, 4, 4),
                ToolTip = tip + "\n(Tab / Shift+Tab: next or last section; D-pad left and right on a controller)",
                Focusable = false,
            };
            AddSection chosen = section;
            tab.Click += (_, _) => ShowAddSection(chosen);
            AddTabs.Children.Add(tab);
        }
    }

    /// <summary>Shows a section (out of the chunk browser), keeping what's typed.</summary>
    void ShowAddSection(AddSection section)
    {
        addSection = section;
        chunkPath.Clear();
        FillAddList(AddFilterBox.Text.Trim());
        StepAddList(1, fromStart: true);
        AddFilterBox.Focus();
    }

    void StepAddSection(int by)
    {
        int at = Array.FindIndex(AddSections, s => s.Section == addSection);
        ShowAddSection(AddSections[(at + by + AddSections.Length) % AddSections.Length].Section);
    }

    /// <summary>Fills the list with one section's rows (All: every section's, in the usual order).</summary>
    void FillAddSection(AddSection section, string filter)
    {
        if (section is AddSection.All or AddSection.Recent) AddRecentRows(filter, section == AddSection.Recent);
        if (section is AddSection.All or AddSection.ThisLevel) AddThisLevelRows(filter);
        if (section is AddSection.All or AddSection.Chunks) FillChunkBrowser(filter);
        if (section is AddSection.All or AddSection.New) AddSchemaRows(filter);
        if (section is AddSection.All or AddSection.GameSets) AddExampleRows(filter);
    }

    /// <summary>Whether the list has anything to add (not only headings and notes).</summary>
    bool AddListHasChoices() => AddList.Items.OfType<ListBoxItem>().Any(i => i.IsEnabled && i.Tag != null);

    /// <summary>Notes something added from the list as the newest recent.</summary>
    static void RememberAdded(object chosen)
    {
        if (chosen is ChunkFolder or ShowUnusedChoice) return;
        recentAdds.Remove(chosen);
        recentAdds.Insert(0, chosen);
        if (recentAdds.Count > MostRecentAdds) recentAdds.RemoveRange(MostRecentAdds, recentAdds.Count - MostRecentAdds);
    }

    /// <summary>Whether a recent can be added here: a copy of an object only in its own file; an invisible wall only where there is a terrain file.</summary>
    bool StillAddable(object recent) => recent switch
    {
        ZoneObject o => zone.Objects.Contains(o),
        BarrierChoice => barrierFile != null,
        _ => true,
    };

    void AddRecentRows(string filter, bool alone)
    {
        var rows = recentAdds.Where(StillAddable).Select(RecentRow)
                             .Where(r => filter.Length == 0 || r.Title.Contains(filter, StringComparison.OrdinalIgnoreCase)).ToList();
        if (rows.Count == 0)
        {
            if (alone) AddList.Items.Add(AddListNote(filter.Length == 0 ? "Nothing added yet: what you add shows here, newest first" : "Nothing you added lately has that name"));
            return;
        }
        if (!alone && filter.Length > 0) return;  // (searching everything: the same rows come in their own sections)
        AddList.Items.Add(AddListHeading("RECENT"));
        foreach (var (_, row) in rows) AddList.Items.Add(row);
    }

    /// <summary>A recent's row, as its own section shows it.</summary>
    (string Title, ListBoxItem Row) RecentRow(object recent)
    {
        switch (recent)
        {
            case ZoneObject o:
                {
                    string className = names.Class(o.ClassHash), label = Label(o).StartsWith('#') ? "" : Label(o);
                    string title = label.Length > 0 ? label : className;
                    return (title, AddListRow(KindOf(o), title, label.Length > 0 ? className : null, "this level", $"Another copy of this file's {className}.", o));
                }
            case SchemaClass type:
                {
                    string title = type.Description is { Length: > 0 } d ? d : type.Name;
                    return (title + " " + type.Name, AddListRow(ObjectKind.Of(type.ZoneClassNames[0], false), title, title != type.Name ? type.Name : null, "new",
                                                               $"Another new {type.Name}, with the schema's defaults.", type));
                }
            case ChunkChoice chunk:
                return (chunk.Chunk, AddListRow(ChunkKind, chunk.Chunk, null, "chunk", $"Another {chunk.Chunk}.", chunk));
            case GeometryChoice piece:
                return (piece.Piece, AddListRow(ObjectKind.Geometry, piece.Piece, null, "geometry", $"Another {piece.Piece} (level geometry).", piece));
            case BarrierChoice:
                return ("Invisible wall", AddListRow(ObjectKind.Regions, "Invisible wall", "invisible_barrier", "", "Another invisible wall.", recent));
            case ObjectExample example:
                {
                    string title = $"{ClassTitle(example.Class)}: {example.Label}";
                    return (title, AddListRow(ObjectKind.Of(example.Class, false), title, example.Place.Zone, "game's set",
                                              $"Another copy of {example.Place.Zone}'s {example.Class} ({example.Label}).", example));
                }
            default:
                return (recent.ToString() ?? "", AddListRow(ObjectKind.Regions, recent.ToString() ?? "", null, "", "", recent));
        }
    }

    /// <summary>Copies of this file's objects (one row per kind and name), and the invisible wall.</summary>
    void AddThisLevelRows(string filter)
    {
        var kinds = zone.Objects
            .GroupBy(o => (Class: names.Class(o.ClassHash), Label: Label(o).StartsWith('#') ? "" : Label(o)))
            .Select(g => (g.Key.Class, g.Key.Label, Example: g.First(), Count: g.Count(), Kind: KindOf(g.First())))
            .Where(k => filter.Length == 0 || k.Class.Contains(filter, StringComparison.OrdinalIgnoreCase) ||
                        k.Label.Contains(filter, StringComparison.OrdinalIgnoreCase))
            .OrderBy(k => ObjectKind.All.IndexOf(k.Kind)).ThenBy(k => k.Label.Length == 0 ? k.Class : k.Label, StringComparer.OrdinalIgnoreCase)
            .ToList();
        if (kinds.Count > 0) AddList.Items.Add(AddListHeading($"COPY ONE OF THIS LEVEL'S ({kinds.Count:N0})"));
        foreach (var (className, label, example, count, kind) in kinds)
            AddList.Items.Add(AddListRow(kind, label.Length > 0 ? label : className, label.Length > 0 ? className : null, count.ToString("N0"),
                                         $"{className}: {count:N0} in this file. A copy of one is added where the middle of the view points.", example));

        // An invisible wall (see LevelEditor.Barriers.cs).
        if (barrierFile != null && (filter.Length == 0 || "invisible wall barrier collision".Contains(filter, StringComparison.OrdinalIgnoreCase)))
        {
            AddList.Items.Add(AddListHeading("INVISIBLE WALL"));
            AddList.Items.Add(AddListRow(ObjectKind.Regions, "Invisible wall", "invisible_barrier", "",
                                         "A wall the player can't go through and nobody sees: a box 10 m wide, 10 m high and 1 m thick, standing where the " +
                                         "middle of the view points (its bb resizes it). It goes into the zone's terrain file on saving.", new BarrierChoice()));
        }
    }

    /// <summary>New objects of the schema's classes: those the game's levels use, then (asked for, or searching) the rest.</summary>
    void AddSchemaRows(string filter)
    {
        if (context.Assets.ZoneSchema is not { } schema) return;
        bool Matches(SchemaClass type) => filter.Length == 0 || type.Name.Contains(filter, StringComparison.OrdinalIgnoreCase) ||
                                          type.Description?.Contains(filter, StringComparison.OrdinalIgnoreCase) == true;
        bool listUnused = showUnusedClasses || filter.Length > 0;
        var all = schema.Classes.Where(c => c.CantMake == null && Matches(c)).ToList();
        var classes = all.Where(c => c.InTheGame || listUnused)
            .Select(c => (Class: c, Kind: ObjectKind.Of(c.ZoneClassNames[0], false), Title: c.Description is { Length: > 0 } title ? title : c.Name))
            .OrderBy(c => !c.Class.InTheGame).ThenBy(c => ObjectKind.All.IndexOf(c.Kind)).ThenBy(c => c.Title, StringComparer.OrdinalIgnoreCase)
            .ToList();
        if (classes.Count > 0) AddList.Items.Add(AddListHeading($"NEW OBJECT ({classes.Count:N0})"));
        foreach (var (type, kind, title) in classes)
            AddList.Items.Add(AddListRow(kind, title, title != type.Name ? type.Name : null, type.InTheGame ? "" : "unused",
                                         $"A new {type.Name}{(type.Description != null ? $" ({type.Description})" : "")}, with every property the schema's " +
                                         "default, added where the middle of the view points." +
                                         (type.InTheGame ? "" : "\nNone of the game's levels have one, so the game may do nothing with it."), type));
        int unused = all.Count(c => !c.InTheGame);
        if (filter.Length == 0 && unused > 0)
            AddList.Items.Add(AddListRow(ObjectKind.Regions, showUnusedClasses ? $"Hide the {unused} classes no level uses" : $"Show the {unused} classes no level uses",
                                         null, showUnusedClasses ? "▴" : "▾",
                                         "Classes in the game's schema that none of its levels have: the game may do nothing with them. (Searching always finds them.)",
                                         new ShowUnusedChoice()));
        var cant = schema.Classes.Where(c => c.CantMake != null && Matches(c)).ToList();
        if (cant.Count > 0)
        {
            var note = AddListNote($"{cant.Count} more can't be made from the schema alone (hover to see why)");
            note.ToolTip = string.Join("\n", cant.Select(c => $"{c.Name}: {c.CantMake}"));
            ToolTipService.SetShowOnDisabled(note, true);
            AddList.Items.Add(note);
        }
    }
}
