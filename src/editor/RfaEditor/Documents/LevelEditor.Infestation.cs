using System.Numerics;
using System.Windows;
using RfaFormats.Levels;
using RfaFormats.Zones;

namespace RfaEditor;

// Game > Infestation...: the Infestation builder (InfestationBuilder) for this level, which takes its markers, buildings
// and special enemies from the zone, and places from where the middle of the view points.
public partial class LevelEditor : IInfestationLevel
{
    InfestationBuilder? infestationBuilder;

    void OnInfestation(object sender, RoutedEventArgs e)
    {
        if (infestationBuilder != null)
        {
            infestationBuilder.Activate();
            return;
        }
        string level = ((IInfestationLevel)this).InfestationLevelName;
        if (!InfestationGame.IsInfestationLevel(Workspace, level))
            context.Log($"Infestation: {level} isn't in Infestation's map list yet (New level makes Infestation levels); the builder can only build those.");
        infestationBuilder = new InfestationBuilder(this, Window.GetWindow(this));
        infestationBuilder.Closed += (_, _) => infestationBuilder = null;
        infestationBuilder.Show();
    }

    /// <summary>The builder, closed with the level (asked to save its setup if changed).</summary>
    void CloseInfestationBuilder() => infestationBuilder?.Close();

    string IInfestationLevel.InfestationLevelName
    {
        get
        {
            string name = LevelGeometry.ZoneNames(zoneName).Last();
            return name.StartsWith("p_", StringComparison.OrdinalIgnoreCase) ? name[2..] : name;
        }
    }

    Workspace IInfestationLevel.InfestationWorkspace => Workspace;

    ZoneFile IInfestationLevel.InfestationZone => zone;

    string IInfestationLevel.InfestationClassName(uint classHash) => names.Class(classHash);

    ZoneObject? IInfestationLevel.InfestationPicked => selected;

    Vector3 IInfestationLevel.InfestationAimPoint() => PointAhead();

    void IInfestationLevel.InfestationPick(ZoneObject obj) => PickInOutliner(obj);

    IEnumerable<uint> IInfestationLevel.InfestationTakenHandles() => TakenHandles();

    void IInfestationLevel.InfestationZoneChanged(IReadOnlyList<ZoneObject> added)
    {
        foreach (ZoneObject o in added)
        {
            scene?.Remove(o);  // (drawn once: one the zone had is drawn again)
            scene?.Add(o);
        }
        ObjectsChanged();
        MarkUnsaved();
    }

    bool IInfestationLevel.InfestationSave() => !unsaved || Save();

    void IInfestationLevel.InfestationLog(string line) => context.Log(line);

    void IInfestationLevel.InfestationRemove(IReadOnlyList<ZoneObject> objects)
    {
        var list = objects.ToList();
        zone.Remove(list);
        foreach (ZoneObject o in list) scene?.Remove(o);
        if (selected != null && list.Contains(selected)) Select(null, focus: false);
        ObjectsChanged();
        MarkUnsaved();
    }

    IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)> IInfestationLevel.InfestationTriangles(ZoneObject obj) =>
        scene?.Triangles(obj) ?? new List<(Vector3 A, Vector3 B, Vector3 C)>();

    float? IInfestationLevel.InfestationGroundAt(float x, float z)
    {
        // The surface below (the ground or level geometry, as drawn), else the ground's height.
        double? surface = SurfaceBelow(x, z, 2000);
        return surface is double y ? (float)y : GroundHeight(x, z);
    }

    // The interface's icons (map_icon_destroy and the rest) aren't textures of their own: each is a part of a bitmap sheet
    // (misc.vpp_pc's bitmap_sheets.xtbl: the sheet's Name, a texture of that name in the interface's texture files, such as
    // ui_bms_maps.tga in interface-maps.cpeg_pc; each image's Name, StartX, StartY, ImageWidth, ImageHeight in it).
    Dictionary<string, (string Sheet, int X, int Y, int W, int H)>? bitmapSheetImages;

    System.Windows.Media.Imaging.BitmapSource? IInfestationLevel.InfestationTexture(string name)
    {
        const string Interface = @"build\pc\cache\interface.vpp_pc";
        if (SheetImage(name) is var (sheet, x, y, w, h) &&
            (context.Assets.Texture(sheet + ".tga", Interface, null, 4096, alpha: true) ?? context.Assets.Texture(sheet, Interface, null, 4096, alpha: true))
            is { } whole)
        {
            try
            {
                var rect = new Int32Rect(x, y, Math.Min(w, whole.PixelWidth - x), Math.Min(h, whole.PixelHeight - y));
                if (rect.Width > 0 && rect.Height > 0)
                {
                    var part = new System.Windows.Media.Imaging.CroppedBitmap(whole, rect);
                    part.Freeze();
                    return part;
                }
            }
            catch (ArgumentException) { }
        }
        return context.Assets.Texture(name, Interface, null, 128, alpha: true)
               ?? context.Assets.Texture(name + ".tga", Interface, null, 128, alpha: true);
    }

    /// <summary>Where an interface image is on its bitmap sheet (bitmap_sheets.xtbl), or null.</summary>
    (string Sheet, int X, int Y, int W, int H)? SheetImage(string name)
    {
        if (bitmapSheetImages == null)
        {
            var images = new Dictionary<string, (string, int, int, int, int)>(StringComparer.OrdinalIgnoreCase);
            if (context.Assets.ReadFile("bitmap_sheets.xtbl", @"build\pc\cache\misc.vpp_pc", null) is var (bytes, _, _))
            {
                string table = System.Text.Encoding.Latin1.GetString(bytes);
                foreach (string sheetText in System.Text.RegularExpressions.Regex.Split(table, "<BitmapSheets>").Skip(1))
                {
                    var sheetName = System.Text.RegularExpressions.Regex.Match(sheetText, @"<Name>([^<]*)</Name>");
                    if (!sheetName.Success) continue;
                    foreach (System.Text.RegularExpressions.Match image in System.Text.RegularExpressions.Regex.Matches(sheetText,
                                 @"<Properties>\s*<Name>([^<]*)</Name>\s*<StartX>(\d+)</StartX>\s*<StartY>(\d+)</StartY>\s*<ImageWidth>(\d+)</ImageWidth>\s*<ImageHeight>(\d+)</ImageHeight>"))
                        images.TryAdd(image.Groups[1].Value.Trim(), (sheetName.Groups[1].Value.Trim(), int.Parse(image.Groups[2].Value),
                            int.Parse(image.Groups[3].Value), int.Parse(image.Groups[4].Value), int.Parse(image.Groups[5].Value)));
                }
            }
            if (images.Count == 0) return null;  // (the game's files aren't indexed yet: again next time)
            bitmapSheetImages = images;
        }
        return bitmapSheetImages.TryGetValue(name, out var found) ? found : null;
    }

    /// <summary>Whether the level is drawn (its scene made), so its buildings can be read for a nav mesh.</summary>
    internal bool SceneReady => IsLoaded && scene != null;

    /// <summary>
    /// Anarchy's Ruin maps (MainWindow.MakeAnarchyRuinMapsIfAsked): the nav mesh made round, into and onto its buildings
    /// (as Game > Infestation... does), then the level saved; what was done.
    /// </summary>
    internal string AnarchyNavMeshAndSave()
    {
        string said = ((IInfestationLevel)this).InfestationNavMeshRoundChunks();
        bool saved = Save();
        return said + (saved ? " Saved." : " It couldn't be saved.");
    }

    string IInfestationLevel.InfestationNavMeshRoundChunks()
    {
        if (!EnsureNavMeshInternal()) return "The nav mesh couldn't be read (see the log).";
        if (!BuildNavMeshFromGround()) return "The nav mesh couldn't be made (see the log).";
        navLayer = ChosenNavMeshLayer == 0 ? navMesh?.People : navMesh?.Vehicles;
        otherLayer = ChosenNavMeshLayer == 0 ? navMesh?.Vehicles : navMesh?.People;
        navMeshBefore = navLayer?.ToBytes();
        ShowNavMesh();
        return $"Nav mesh made again round, into and onto the buildings and props: {navMesh?.People?.Cells.Length ?? 0} cells for people. Save the level (Build saves it) to write it; see it with the NavMesh tool (N).";
    }

    (Vector3 Point, float Distance)? IInfestationLevel.InfestationNavNearest(Vector3 at) => ((IMissionLevel)this).MissionNavNearest(at);

    Vector3 IInfestationLevel.InfestationOnGround(Vector3 at)
    {
        // The surface below (the ground or level geometry, as drawn), else the ground's height; then onto the nav mesh if it is near.
        double? surface = SurfaceBelow(at.X, at.Z, at.Y + 60) ?? SurfaceBelow(at.X, at.Z, at.Y + 2000);
        var grounded = new Vector3(at.X, surface is double y ? (float)y : GroundHeight(at.X, at.Z), at.Z);
        return ((IMissionLevel)this).MissionNavNearest(grounded) is { } on && on.Distance < 12 ? on.Point + new Vector3(0, 0.3f, 0) : grounded + new Vector3(0, 0.3f, 0);
    }

    IReadOnlyList<ZoneObject>? IInfestationLevel.InfestationAddFromGame(string rigName, Vector3 at)
    {
        Task<IReadOnlyDictionary<uint, List<ObjectExample>>> found = context.Assets.ObjectExamples();
        if (!found.IsCompletedSuccessfully)
        {
            context.Log("Infestation: the editor is still finding the game's monoliths and tentacles (once). Try again in a moment.");
            return null;
        }
        // The game's set of that rig (an Infestation map's first, as it was made for one).
        ObjectExample? example = found.Result.Values.SelectMany(list => list)
            .Where(e => e.Class.Equals("object_anim_rig", StringComparison.OrdinalIgnoreCase) && e.Label.Equals(rigName, StringComparison.OrdinalIgnoreCase))
            .OrderByDescending(e => e.Place.Archive.Contains("mp_inf", StringComparison.OrdinalIgnoreCase))
            .FirstOrDefault();
        if (example == null)
        {
            context.Log($"Infestation: no {rigName} was found in the game's levels.");
            return null;
        }
        return AddExample(example, at);
    }
}
