using System.Numerics;
using System.Text;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using RfaFormats.Missions;
using RfaFormats.Zones;

namespace RfaEditor;

// Game > Missions...: the mission builder (MissionBuilder) for this level's custom missions, which takes places from
// where the middle of the view points and targets from the picked object.
public partial class LevelEditor : IMissionLevel
{
    // The builder is this level's part in the window's Missions panel (it follows the zone tab you work in, as the
    // outliner and inspector do), made the first time it's shown; Game > Missions... brings the panel forward.
    MissionBuilder? missionBuilder;

    FrameworkElement MissionsPanel()
    {
        if (missionBuilder != null) return missionBuilder;
        string gameFolder = context.Workspace.GameFolder;
        missionBuilder = new MissionBuilder(this, gameFolder, gameFolder,
            () => context.Workspace.ReadAsGameSeesIt("squads.xtbl") is { } table ? Encoding.Latin1.GetString(table) : null);
        return missionBuilder;
    }

    void OnMissions(object sender, RoutedEventArgs e)
    {
        MissionsPanel();
        context.ShowPanel?.Invoke("missions");
    }

    void ShowMissionMarkersOff()
    {
        if (missionContent == null) return;
        SceneViewport.Children.Remove(missionContent);
        missionContent = null;
    }

    /// <summary>Whether the missions may be left as they are (asked to save them if changed); false: stay.</summary>
    bool ConfirmMissionsClose() => missionBuilder?.ConfirmLeave() ?? true;

    string IMissionLevel.MissionLevelName => CustomMission.LevelOf(zoneName);

    byte IMissionLevel.MissionHandleZone =>
        zone.Objects.Where(o => (o.Handle & 0xFFFF0000) != ZoneFile.EditorOnlyHandles && o.Handle != ZoneObject.None)
            .GroupBy(o => (byte)(o.Handle >> 24)).OrderByDescending(g => g.Count()).Select(g => g.Key).FirstOrDefault();

    Vector3 IMissionLevel.MissionAimPoint() => PointAhead();

    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? IMissionLevel.MissionPickedObject()
    {
        if (selected == null || !zone.Objects.Contains(selected) || (selected.Handle & 0xFFFF0000) == ZoneFile.EditorOnlyHandles) return null;
        string label = Label(selected);
        return (selected.Handle, selected.Number, $"{names.Class(selected.ClassHash)} {(label.StartsWith('#') ? "" : label)}".Trim(), selected.Placement.Position, names.Class(selected.ClassHash));
    }

    void IMissionLevel.MissionLog(string line) => context.Log(line);

    IReadOnlyList<string> IMissionLevel.MissionChoices(string function, int parameter, string parameterName) =>
        context.Assets.ScriptTextChoices(function, parameter, parameterName);

    IReadOnlyList<string> IMissionLevel.MissionPropertyChoices(string className, string propertyName)
    {
        if (context.Assets.ZoneSchema?.Property(NameHashes.ClassHash(className), NameHashes.PropertyHash(propertyName)) is not { } property) return [];
        if (property.Choices.Count > 0) return property.Choices;
        return property.Populate != null ? context.Assets.Choices(property.Populate) : [];
    }

    string? IMissionLevel.MissionGameTable(string fileName) =>
        context.Workspace.ReadAsGameSeesIt(fileName) is { } data ? Encoding.Latin1.GetString(data) : null;

    string? IMissionLevel.MissionOpenFile(string fileName)
    {
        if (context.Assets.PlacesOf(fileName).Select(p => ((string Archive, string? Container)?)p).FirstOrDefault() is not { } place)
            return $"{fileName} isn't in the game's files.";
        RfaFormats.Packfile pack = place.Container == null ? context.Workspace.Archive(place.Archive) : context.Workspace.Container(place.Archive, place.Container);
        if (pack.Find(fileName) is not { } entry) return $"{fileName} couldn't be found in {place.Container ?? place.Archive}.";
        var file = new GameFile(pack, entry, place.Archive, place.Container);
        if (fileName.EndsWith(".xtbl", StringComparison.OrdinalIgnoreCase)) context.OpenTable(file);
        else context.OpenLevel(file);
        return null;
    }

    byte[]? IMissionLevel.MissionReadFile(string fileName) => context.Assets.ReadAnywhere(fileName);

    // ---- Hubs: their objects in this level's zone (HubLayer.AddToLevel), one undoable change.
    string? IMissionLevel.MissionPutHubs(IReadOnlyList<MissionHub> hubs)
    {
        List<ZoneObject> old = zone.Objects.Where(o => HubLayer.IsHubObject(o.Handle)).ToList();
        if (old.Count == 0 && hubs.Count == 0) return null;
        RemovedObjects? removedOld = old.Count > 0 ? zone.Remove(old) : null;
        foreach (ZoneObject o in old) scene?.Remove(o);
        List<ZoneObject> made;
        try
        {
            made = HubLayer.AddToLevel(hubs, zone, ((IMissionLevel)this).MissionHandleZone);
        }
        catch
        {
            if (removedOld != null) { zone.PutBack(removedOld); foreach (ZoneObject o in old) scene?.Add(o); }
            throw;
        }
        foreach (ZoneObject o in made) scene?.Add(o);
        RemovedObjects? removedNew = null;
        Record(new Change(made.Count > 0 ? made[0] : null, "Put the hub into the level",
            Undo: () =>
            {
                removedNew = made.Count > 0 ? zone.Remove(made) : null;
                foreach (ZoneObject o in made) scene?.Remove(o);
                if (removedOld != null) { zone.PutBack(removedOld); foreach (ZoneObject o in old) scene?.Add(o); }
            },
            Redo: () =>
            {
                removedOld = old.Count > 0 ? zone.Remove(old) : null;
                foreach (ZoneObject o in old) scene?.Remove(o);
                if (removedNew != null) { zone.PutBack(removedNew); foreach (ZoneObject o in made) scene?.Add(o); }
            },
            AddsOrRemoves: true));
        ObjectsChanged();
        // Saved with them at once: the game only has them from the level's file (a hub runs in its level).
        bool saved = Save();
        string what = hubs.Count == 0
            ? $"the hub's {old.Count} objects taken out of the level"
            : $"{string.Join(", ", hubs.Select(h => h.Name))} put into the level ({made.Count} objects, handles {made[0].Handle:X8}..{made[^1].Handle:X8})";
        return what + (saved ? ", and the level saved." : ". The level isn't saved yet: save it before playing.");
    }

    // ---- The mission builder's places in the view: posts for points (the start, squads, a closet, a target), see-through
    // rings for spheres (an area to reach, the mission's area); the picked objective's brighter.
    ModelVisual3D? missionContent;

    void IMissionLevel.ShowMissionMarkers(IReadOnlyList<MissionMarker> markers)
    {
        if (missionContent == null)
        {
            if (markers.Count == 0) return;
            missionContent = new ModelVisual3D();
            SceneViewport.Children.Add(missionContent);
        }
        var drawn = new Model3DGroup();
        foreach (MissionMarker marker in markers)
        {
            Color colour = marker.Kind switch
            {
                MissionMarkerKind.Start => Color.FromRgb(70, 200, 90),
                MissionMarkerKind.Squad => Color.FromRgb(230, 70, 60),
                MissionMarkerKind.Closet => Color.FromRgb(190, 80, 230),
                MissionMarkerKind.Area => Color.FromRgb(240, 200, 60),
                MissionMarkerKind.Target => Color.FromRgb(250, 130, 40),
                MissionMarkerKind.StartArea => Color.FromRgb(60, 220, 220),
                MissionMarkerKind.Respawn => Color.FromRgb(150, 240, 150),
                MissionMarkerKind.Removed => Color.FromRgb(160, 160, 160),
                MissionMarkerKind.EventArea => Color.FromRgb(240, 120, 200),
                MissionMarkerKind.EventPlace => Color.FromRgb(255, 240, 120),
                MissionMarkerKind.Giver => Color.FromRgb(90, 200, 255),
                MissionMarkerKind.StartNode => Color.FromRgb(255, 255, 255),
                MissionMarkerKind.Ally => Color.FromRgb(80, 220, 120),
                MissionMarkerKind.Vehicle => Color.FromRgb(200, 160, 90),
                _ => Color.FromRgb(80, 150, 240),
            };
            byte alpha = marker.Picked ? (byte)230 : (byte)110;
            Vector3 at = marker.At;
            if (marker.Radius > 0)
            {
                var ring = Enumerable.Range(0, 48).Select(i => new Vector2(at.X + marker.Radius * MathF.Cos(i * MathF.Tau / 48),
                                                                           at.Z + marker.Radius * MathF.Sin(i * MathF.Tau / 48))).ToList();
                float height = marker.Kind == MissionMarkerKind.MissionArea ? 12 : 4;
                drawn.Children.Add(Walls(ring, at.Y - 1, at.Y + height, Look(colour, (byte)(alpha / 3))));
                drawn.Children.Add(Post(at, 0.3f, 3, Look(colour, alpha)));
            }
            else
            {
                float tall = marker.Kind is MissionMarkerKind.Start or MissionMarkerKind.Closet or MissionMarkerKind.Respawn or MissionMarkerKind.Giver ? 3 : marker.Kind == MissionMarkerKind.Vehicle ? 4 : marker.Kind == MissionMarkerKind.Target ? 6 : 2.2f;
                drawn.Children.Add(Post(at, marker.Kind == MissionMarkerKind.Closet ? 0.8f : marker.Kind == MissionMarkerKind.Vehicle ? 2.5f : 0.4f, tall, Look(colour, alpha)));
            }
        }
        drawn.Freeze();
        missionContent.Content = markers.Count == 0 ? null : drawn;
    }

    /// <summary>An upright box standing at a point of the game's space (the view's Z is the game's -Z).</summary>
    static GeometryModel3D Post(Vector3 at, float width, float height, Material look)
    {
        var place = new Transform3DGroup();
        place.Children.Add(new ScaleTransform3D(width, height, width));
        place.Children.Add(new TranslateTransform3D(at.X, at.Y + height / 2, -at.Z));
        return new GeometryModel3D(UnitCube, look) { BackMaterial = look, Transform = place };
    }
}
