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
    void OnMissions(object sender, RoutedEventArgs e)
    {
        if (Window.GetWindow(this) is not { } window) return;
        string gameFolder = context.Workspace.GameFolder;
        MissionBuilder.Open(window, this, gameFolder, gameFolder,
            () => context.Workspace.ReadAsGameSeesIt("squads.xtbl") is { } table ? Encoding.Latin1.GetString(table) : null);
    }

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
                float tall = marker.Kind is MissionMarkerKind.Start or MissionMarkerKind.Closet or MissionMarkerKind.Respawn or MissionMarkerKind.Giver ? 3 : marker.Kind == MissionMarkerKind.Target ? 6 : 2.2f;
                drawn.Children.Add(Post(at, marker.Kind == MissionMarkerKind.Closet ? 0.8f : 0.4f, tall, Look(colour, alpha)));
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
