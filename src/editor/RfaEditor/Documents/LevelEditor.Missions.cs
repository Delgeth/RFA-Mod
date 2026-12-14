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
        missionPicked = null;
        missionMarkers = [];
        missionHitOf.Clear();
        missionModels = null;
        if (missionContent == null) return;
        SceneViewport.Children.Remove(missionContent);
        missionContent = null;
    }

    /// <summary>Whether the missions may be left as they are (asked to save them if changed); false: stay.</summary>
    bool ConfirmMissionsClose() => missionBuilder?.ConfirmLeave() ?? true;

    string IMissionLevel.MissionLevelName => CustomMission.LevelOf(zoneName);

    byte IMissionLevel.MissionHandleZone =>
        zone.Objects.Where(o => (o.Handle & 0xFFFF0000) is not (ZoneFile.EditorOnlyHandles or ZoneFile.MissionObjectHandles) && o.Handle != ZoneObject.None)
            .GroupBy(o => (byte)(o.Handle >> 24)).OrderByDescending(g => g.Count()).Select(g => g.Key).FirstOrDefault();

    Vector3 IMissionLevel.MissionAimPoint() => PointAhead();

    Vector3 IMissionLevel.MissionEyePoint() => new((float)camera.Position.X, (float)camera.Position.Y, (float)-camera.Position.Z);

    void IMissionLevel.MissionViewFrom(Vector3 eye, Vector3 at)
    {
        var way = new Vector3D(at.X - eye.X, at.Y - eye.Y, -(at.Z - eye.Z));
        if (way.Length < 0.01) return;
        way.Normalize();
        if (FollowGameBox.IsChecked == true) FollowGameBox.IsChecked = false;
        camera.Position = new Point3D(eye.X, eye.Y, -eye.Z);
        camera.Pitch = Math.Asin(Math.Clamp(way.Y, -1, 1));
        camera.Yaw = Math.Atan2(way.X, way.Z);
        UpdateCamera();
    }

    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? IMissionLevel.MissionPickedObject()
    {
        // (A mission's own object may be picked too: the pack's build names it by its handle in the mission's layer.)
        if (selected == null || !zone.Objects.Contains(selected) || (selected.Handle & 0xFFFF0000) is ZoneFile.EditorOnlyHandles) return null;
        string label = Label(selected) + (IsMissionObject(selected) ? " [mission]" : "");
        return (selected.Handle, selected.Number, $"{names.Class(selected.ClassHash)} {(label.StartsWith('#') ? "" : label)}".Trim(), selected.Placement.Position, names.Class(selected.ClassHash));
    }

    void IMissionLevel.MissionLog(string line) => context.Log(line);

    void IMissionLevel.MissionPackWritten() => context.Workspace.ArchivesRewritten(System.IO.Path.Combine("build", "dlc07"));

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

    System.Windows.Media.Imaging.BitmapSource? IMissionLevel.MissionViewPicture()
    {
        try
        {
            if (gpuView != null && GpuViewBox.IsChecked == true) return gpuView.ReadPixels();
            int width = (int)Math.Max(1, SceneViewport.ActualWidth), height = (int)Math.Max(1, SceneViewport.ActualHeight);
            var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
            var back = new DrawingVisual();
            using (DrawingContext dc = back.RenderOpen()) dc.DrawRectangle(Theme.Brush("ViewportBrush"), null, new Rect(0, 0, width, height));
            bitmap.Render(back);
            bitmap.Render(SceneViewport);
            return bitmap;
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or System.Runtime.InteropServices.COMException)
        {
            context.Log("The view couldn't be taken as a picture: " + ex.Message);
            return null;
        }
    }

    string IMissionLevel.MissionMakeThumbnail(string image, string pictureFile) => MissionPictures.Make(context.Workspace, image, pictureFile);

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

    bool IMissionLevel.MissionLevelIsOwn => context.Workspace.IsNewArchive(archive);

    bool IMissionLevel.MissionLevelUnsaved => unsaved;

    (string FileName, byte[] Data)? IMissionLevel.MissionLevelArchive()
    {
        if (!context.Workspace.IsNewArchive(archive)) return null;
        // Every file as the game will see it: the editor's edits of its containers (ns_base with the zone, ...) folded in.
        RfaFormats.Packfile own = context.Workspace.Archive(archive);
        var files = own.Entries.Select(e => (e.Name, context.Workspace.Read(archive, e.Name))).ToList();
        string temp = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"rfa_export_{Guid.NewGuid():N}.vpp_pc");
        try
        {
            RfaFormats.Packfile.Write(temp, files, own.IsCompressed);
            return (System.IO.Path.GetFileName(archive), System.IO.File.ReadAllBytes(temp));
        }
        finally
        {
            if (System.IO.File.Exists(temp)) System.IO.File.Delete(temp);
        }
    }

    // ---- A mission's own objects: zone objects in the open zone with handles 0xFFFD.... (ZoneFile.MissionObjectHandles),
    // edited as any object (the Add list, the handles, the inspector, the controller, magnets, copies, undo), never saved
    // with the level (see ZoneBytesWithoutGeometry) and never sent to the game live; the builder keeps them with their
    // missions (CustomMission.Objects) and Build pack puts them into the missions' layers.
    static bool IsMissionObject(ZoneObject obj) => (obj.Handle & 0xFFFF0000) == ZoneFile.MissionObjectHandles;

    uint NextMissionHandle()
    {
        uint most = zone.Objects.Where(IsMissionObject).Select(o => o.Handle & 0xFFFF).DefaultIfEmpty(0u).Max();
        if (most >= 0xFFFE) throw new InvalidOperationException("no handles are left for missions' objects");
        return ZoneFile.MissionObjectHandles | (most + 1);
    }

    IReadOnlyList<uint> IMissionLevel.MissionPutObjects(IReadOnlyList<byte[]> blocks)
    {
        var handles = new List<uint>();
        foreach (byte[] block in blocks)
        {
            ZoneObject obj;
            // Its own handle kept when it is free (events name a mission's objects by it), else a new one.
            try
            {
                ZoneObject kept = ZoneFile.FromBlock(block);
                uint own = kept.Handle;
                bool free = (own & 0xFFFF0000) == ZoneFile.MissionObjectHandles && (own & 0xFFFF) is > 0 and < 0xFFFF
                            && zone.Objects.All(o => o.Handle != own);
                obj = ZoneFile.Copy(kept, free ? own : NextMissionHandle());
            }
            catch (Exception ex) when (ex is System.IO.InvalidDataException or InvalidOperationException or ArgumentException)
            {
                context.Log($"Missions: an object of a mission couldn't be read ({ex.Message}); left out.");
                continue;
            }
            zone.Insert(zone.Objects.Count, obj);
            scene?.Add(obj);
            handles.Add(obj.Handle);
        }
        if (handles.Count > 0) ObjectsChanged();
        return handles;
    }

    IReadOnlyList<(uint Handle, byte[] Block)> IMissionLevel.MissionObjectsNow() =>
        zone.Objects.Where(IsMissionObject).Select(o => (o.Handle, o.ToBlock())).ToList();

    void IMissionLevel.MissionRemoveObjects(IReadOnlyCollection<uint> handles)
    {
        var going = zone.Objects.Where(o => IsMissionObject(o) && handles.Contains(o.Handle)).ToList();
        if (going.Count == 0) return;
        if (selected != null && going.Contains(selected)) Select(null, focus: false);
        zone.Remove(going);
        foreach (ZoneObject o in going) scene?.Remove(o);
        ObjectsChanged();
    }

    uint? IMissionLevel.MissionPickedObjectHandle => selected != null && IsMissionObject(selected) ? selected.Handle : null;

    void IMissionLevel.MissionSelectObject(uint handle)
    {
        if (zone.Objects.FirstOrDefault(o => o.Handle == handle) is { } obj) { PickInOutliner(obj); FocusOnSelected(); }
    }

    /// <summary>The picked object of the level made a mission's (a copy with a mission object's handle in its place, attached to nothing), or back; one step to undo.</summary>
    string? IMissionLevel.MissionTakeOrGivePicked(bool take)
    {
        if (selected == null || !Editable(selected)) return "Pick an object of this level first.";
        if (IsGeometry(selected) || IsBarrier(selected) || (selected.Handle & 0xFFFF0000) == ZoneFile.EditorOnlyHandles)
            return "Level geometry and invisible walls can't be a mission's.";
        if (take == IsMissionObject(selected)) return take ? "It is a mission's already." : "It isn't a mission's.";
        if (!take && !context.Assets.IndexReady) return "The editor is still reading the game's files (for a handle no other file uses). Try again in a few seconds.";
        ZoneObject original = selected;
        int at = original.Index;
        ZoneObject copy;
        try { copy = ZoneFile.Copy(original, take ? NextMissionHandle() : zone.NewLevelHandle(original.ClassHash, TakenHandles())); }
        catch (InvalidOperationException ex) { return ex.Message; }
        RemovedObjects removedOriginal = zone.Remove(original);
        scene?.Remove(original);
        zone.Insert(Math.Min(at, zone.Objects.Count), copy);
        scene?.Add(copy);
        RemovedObjects? removedCopy = null;
        Record(new Change(copy, take ? "Make the mission's" : "Give back to the level",
            Undo: () =>
            {
                removedCopy = zone.Remove(copy);
                scene?.Remove(copy);
                zone.PutBack(removedOriginal);
                scene?.Add(original);
            },
            Redo: () =>
            {
                removedOriginal = zone.Remove(original);
                scene?.Remove(original);
                if (removedCopy != null) zone.PutBack(removedCopy);
                scene?.Add(copy);
            },
            AddsOrRemoves: true));
        ObjectsChanged();
        PickInOutliner(copy);
        return null;
    }

    // ---- The level's nav mesh, for where squads are put: the game puts a squad's people on the navigation mesh (its people
    // layer), so a node off it (on a roof, in the air, where the aim missed) has them spawn at the nearest walkable spot,
    // which can be far away. Read once (or the one the NavMesh tool is changing), its cells in 16 m squares.
    RfaFormats.Meshes.NavigationLayer? missionNav;
    Dictionary<(int, int), List<int>>? missionNavSquares;
    bool missionNavRead;
    const float NavSquare = 16;

    (Vector3 Point, float Distance)? IMissionLevel.MissionNavNearest(Vector3 at)
    {
        RfaFormats.Meshes.NavigationLayer? layer = navMesh?.People ?? MissionNavFromFile();
        if (layer == null || layer.Cells.Length == 0) return null;
        if (layer != missionNav || missionNavSquares == null)
        {
            missionNav = layer;
            missionNavSquares = [];
            for (int c = 0; c < layer.Cells.Length; c++)
            {
                ushort[] corners = layer.Cells[c].Vertices;
                if (corners.Length < 3) continue;
                float x0 = float.MaxValue, z0 = float.MaxValue, x1 = float.MinValue, z1 = float.MinValue;
                foreach (ushort k in corners)
                {
                    if (k >= layer.Vertices.Length) continue;
                    Vector3 v = layer.Vertices[k];
                    x0 = MathF.Min(x0, v.X); x1 = MathF.Max(x1, v.X); z0 = MathF.Min(z0, v.Z); z1 = MathF.Max(z1, v.Z);
                }
                if (x0 > x1) continue;
                for (int gx = (int)MathF.Floor(x0 / NavSquare); gx <= (int)MathF.Floor(x1 / NavSquare); gx++)
                    for (int gz = (int)MathF.Floor(z0 / NavSquare); gz <= (int)MathF.Floor(z1 / NavSquare); gz++)
                    {
                        if (!missionNavSquares.TryGetValue((gx, gz), out List<int>? list)) missionNavSquares[(gx, gz)] = list = [];
                        list.Add(c);
                    }
            }
        }
        // The cells in the squares within 48 m of the point: the nearest point on any of their triangles.
        int cx = (int)MathF.Floor(at.X / NavSquare), cz = (int)MathF.Floor(at.Z / NavSquare);
        float best = float.MaxValue;
        Vector3 nearest = at;
        var seen = new HashSet<int>();
        for (int gx = cx - 3; gx <= cx + 3; gx++)
            for (int gz = cz - 3; gz <= cz + 3; gz++)
            {
                if (!missionNavSquares.TryGetValue((gx, gz), out List<int>? cells)) continue;
                foreach (int c in cells)
                {
                    if (!seen.Add(c)) continue;
                    ushort[] corners = layer.Cells[c].Vertices;
                    if (corners.Any(k => k >= layer.Vertices.Length)) continue;
                    for (int t = 1; t + 1 < corners.Length; t++)
                    {
                        Vector3 p = ClosestOnTriangle(at, layer.Vertices[corners[0]], layer.Vertices[corners[t]], layer.Vertices[corners[t + 1]]);
                        float d = Vector3.Distance(p, at);
                        if (d < best) { best = d; nearest = p; }
                    }
                }
            }
        return best == float.MaxValue ? (at, float.PositiveInfinity) : (nearest, best);
    }

    /// <summary>The zone's nav mesh as the game has it (its people layer), read once; null if it has none.</summary>
    RfaFormats.Meshes.NavigationLayer? MissionNavFromFile()
    {
        if (missionNavRead) return missionNav;
        if (!context.Assets.IndexReady) return null;
        missionNavRead = true;
        try
        {
            if (context.Assets.ReadFile(TerrainZone + ".navdata_pc", archive, container) is { } file)
                missionNav = RfaFormats.Meshes.NavigationFile.Read(file.Data).People;
        }
        catch (Exception ex) when (ex is System.IO.InvalidDataException or ArgumentException or IndexOutOfRangeException)
        {
            context.Log($"Missions: the zone's nav mesh couldn't be read ({ex.Message}).");
        }
        return missionNav;
    }

    /// <summary>The point of a triangle nearest a point (Ericson's, Real-Time Collision Detection 5.1.5).</summary>
    static Vector3 ClosestOnTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c)
    {
        Vector3 ab = b - a, ac = c - a, ap = p - a;
        float d1 = Vector3.Dot(ab, ap), d2 = Vector3.Dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;
        Vector3 bp = p - b;
        float d3 = Vector3.Dot(ab, bp), d4 = Vector3.Dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;
        float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
        Vector3 cp = p - c;
        float d5 = Vector3.Dot(ab, cp), d6 = Vector3.Dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;
        float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
        float va = d3 * d6 - d5 * d4;
        if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return b + (c - b) * ((d4 - d3) / (d4 - d3 + d5 - d6));
        float denom = 1 / (va + vb + vc);
        return a + ab * (vb * denom) + ac * (vc * denom);
    }

    // ---- Hubs and sectors: their objects in this level's zone (HubLayer.AddToLevel, SectorLayer.AddToLevel), each one
    // undoable change, and the level saved (the game only has them from the level's file: they run in the level).
    string? IMissionLevel.MissionPutHubs(IReadOnlyList<MissionHub> hubs) =>
        PutLevelPart(HubLayer.IsHubObject, () => HubLayer.AddToLevel(hubs, zone, ((IMissionLevel)this).MissionHandleZone),
                     "Put the hub into the level", "the hub's", hubs.Select(h => h.Name).ToList());

    string? IMissionLevel.MissionPutSectors(IReadOnlyList<MissionSector> sectors) =>
        PutLevelPart(SectorLayer.IsSectorObject, () => SectorLayer.AddToLevel(sectors, zone, ((IMissionLevel)this).MissionHandleZone),
                     "Put the sectors into the level", "the sectors'", sectors.Where(s => s.Targets.Count > 0).Select(s => s.Name).ToList());

    string? PutLevelPart(Func<uint, bool> isPart, Func<List<ZoneObject>> make, string changeName, string whose, List<string> names)
    {
        List<ZoneObject> old = zone.Objects.Where(o => isPart(o.Handle)).ToList();
        List<ZoneObject>? made = null;
        if (old.Count == 0 && names.Count == 0) return null;
        RemovedObjects? removedOld = old.Count > 0 ? zone.Remove(old) : null;
        foreach (ZoneObject o in old) scene?.Remove(o);
        try
        {
            made = make();
        }
        catch
        {
            if (removedOld != null) { zone.PutBack(removedOld); foreach (ZoneObject o in old) scene?.Add(o); }
            throw;
        }
        if (old.Count == 0 && made.Count == 0) return null;  // (sectors with no targets: nothing in the level)
        foreach (ZoneObject o in made) scene?.Add(o);
        RemovedObjects? removedNew = null;
        List<ZoneObject> madeNow = made;
        Record(new Change(made.Count > 0 ? made[0] : null, changeName,
            Undo: () =>
            {
                removedNew = madeNow.Count > 0 ? zone.Remove(madeNow) : null;
                foreach (ZoneObject o in madeNow) scene?.Remove(o);
                if (removedOld != null) { zone.PutBack(removedOld); foreach (ZoneObject o in old) scene?.Add(o); }
            },
            Redo: () =>
            {
                removedOld = old.Count > 0 ? zone.Remove(old) : null;
                foreach (ZoneObject o in old) scene?.Remove(o);
                if (removedNew != null) { zone.PutBack(removedNew); foreach (ZoneObject o in madeNow) scene?.Add(o); }
            },
            AddsOrRemoves: true));
        ObjectsChanged();
        bool saved = Save();
        string what = made.Count == 0
            ? $"{whose} {old.Count} objects taken out of the level"
            : $"{string.Join(", ", names)} put into the level ({made.Count} objects, handles {made[0].Handle:X8}..{made[^1].Handle:X8})";
        return what + (saved ? ", and the level saved." : ". The level isn't saved yet: save it before playing.");
    }

    // ---- The mission builder's places in the view: squads, givers, vehicles, exos, turrets and the player drawn with
    // their models on a ring of their colour; other points as posts, spheres (an area to reach, the mission's area) as
    // see-through rings. A place can be picked (a click on it) and dragged or turned with the handles, removed (Delete)
    // or copied (Ctrl+D); a right click (without moving) offers what can be added to the mission where it was.
    ModelVisual3D? missionContent;
    IReadOnlyList<MissionMarker> missionMarkers = [];
    readonly Dictionary<Model3D, MissionMarker> missionHitOf = [];  // each place's geometry, for clicks
    MissionMarker? missionPicked;                                     // the place picked in the view
    ObjectModels? missionModels;
    bool missionDragging;
    Vector3 missionDragStart;
    float missionFacingStart;
    Point? rightPressedAt;

    void IMissionLevel.ShowMissionMarkers(IReadOnlyList<MissionMarker> markers)
    {
        missionMarkers = markers;
        bool hadPick = missionPicked != null;
        missionPicked = missionPicked?.Key is { } key ? markers.FirstOrDefault(m => m.Key is { } k && k.Equals(key)) : null;
        missionHitOf.Clear();
        if (missionContent == null)
        {
            if (markers.Count == 0) return;
            missionContent = new ModelVisual3D();
            SceneViewport.Children.Add(missionContent);
        }
        var drawn = new Model3DGroup();
        foreach (MissionMarker marker in markers)
        {
            Color colour = MarkerColour(marker.Kind);
            bool pickedHere = marker == missionPicked;
            byte alpha = marker.Picked || pickedHere ? (byte)230 : (byte)110;
            Vector3 at = marker.At;
            var piece = new Model3DGroup();  // what a click on it picks
            if (marker.Shape is { Box: true } box)
            {
                drawn.Children.Add(Walls(box.Corners(at), at.Y - 1, at.Y - 1 + box.Height, Look(colour, (byte)(alpha / 3))));
                piece.Children.Add(Post(at, 0.3f, 3, Look(colour, alpha)));
            }
            else if (marker.Radius > 0)
            {
                if (marker.Kind == MissionMarkerKind.NodeRing)  // a giver's ring: low, like the game's ground marker
                    drawn.Children.Add(Walls(Ring(at, marker.Radius), at.Y - 0.1, at.Y + 0.25, Look(colour, alpha)));
                else
                {
                    drawn.Children.Add(Walls(Ring(at, marker.Radius), at.Y - 1, at.Y + (marker.Kind == MissionMarkerKind.MissionArea ? 12 : 4), Look(colour, (byte)(alpha / 3))));
                    piece.Children.Add(Post(at, 0.3f, 3, Look(colour, alpha)));
                }
            }
            else if (MarkerModel(marker) is { } model)
            {
                piece.Children.Add(model);
                float size = marker.Look is MissionLook.VehicleSet or MissionLook.Exo or MissionLook.Turret ? 2.6f : 0.8f;
                drawn.Children.Add(Walls(Ring(at, size), at.Y - 0.3, at.Y + 0.12, Look(colour, alpha)));
            }
            else
            {
                float tall = marker.Kind is MissionMarkerKind.Start or MissionMarkerKind.Closet or MissionMarkerKind.Respawn or MissionMarkerKind.Giver ? 3 : marker.Kind == MissionMarkerKind.Vehicle ? 4 : marker.Kind == MissionMarkerKind.Target ? 6 : 2.2f;
                piece.Children.Add(Post(at, marker.Kind == MissionMarkerKind.Closet ? 0.8f : marker.Kind == MissionMarkerKind.Vehicle ? 2.5f : 0.4f, tall, Look(colour, alpha)));
            }
            if (pickedHere) drawn.Children.Add(Post(at + new Vector3(0, 2.5f, 0), 0.08f, 40, Look(Color.FromRgb(255, 255, 255), 200)));  // a beam over the picked place
            if (marker.Warning.Length > 0)  // off the nav mesh: a red ring and a red post over it
            {
                drawn.Children.Add(Walls(Ring(at, 1.6f), at.Y - 0.3, at.Y + 0.5, Look(Color.FromRgb(255, 40, 40), 200)));
                drawn.Children.Add(Post(at + new Vector3(0, 2.6f, 0), 0.25f, 1.2f, Look(Color.FromRgb(255, 40, 40), 230)));
            }
            if (marker.Line is { Count: > 1 } line) drawn.Children.Add(Ribbon(line, 0.5f, Look(colour, (byte)(alpha * 2 / 3))));
            drawn.Children.Add(piece);
            if (marker.MoveTo != null || marker.Pick != null)
                foreach (GeometryModel3D leaf in Leaves(piece)) missionHitOf[leaf] = marker;
        }
        missionContent.Content = markers.Count == 0 ? null : drawn;
        if (hadPick && missionPicked == null) ShowMissionPick();
        else if (missionPicked != null) ShowGizmo();
    }

    static Color MarkerColour(MissionMarkerKind kind) => kind switch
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
        MissionMarkerKind.PathPoint => Color.FromRgb(255, 150, 90),
        MissionMarkerKind.Goal => Color.FromRgb(255, 200, 120),
        MissionMarkerKind.NodeRing => Color.FromRgb(120, 230, 255),
        _ => Color.FromRgb(80, 150, 240),
    };

    /// <summary>A see-through band from point to point (a patrol's route, the way to a squad's goal), a little above the ground.</summary>
    static GeometryModel3D Ribbon(IReadOnlyList<Vector3> points, float height, Material look)
    {
        var mesh = new MeshGeometry3D();
        for (int i = 0; i + 1 < points.Count; i++)
        {
            Vector3 a = points[i], b = points[i + 1];
            int first = mesh.Positions.Count;
            mesh.Positions.Add(new Point3D(a.X, a.Y + 0.2, -a.Z));
            mesh.Positions.Add(new Point3D(b.X, b.Y + 0.2, -b.Z));
            mesh.Positions.Add(new Point3D(b.X, b.Y + 0.2 + height, -b.Z));
            mesh.Positions.Add(new Point3D(a.X, a.Y + 0.2 + height, -a.Z));
            foreach (int corner in new[] { 0, 1, 2, 0, 2, 3 }) mesh.TriangleIndices.Add(first + corner);
        }
        mesh.Freeze();
        return new GeometryModel3D(mesh, look) { BackMaterial = look };
    }

    static List<Vector2> Ring(Vector3 at, float radius) =>
        Enumerable.Range(0, 48).Select(i => new Vector2(at.X + radius * MathF.Cos(i * MathF.Tau / 48), at.Z + radius * MathF.Sin(i * MathF.Tau / 48))).ToList();

    /// <summary>A place's model (a squad's leader, a character, a vehicle, an exo, a turret) where it is, turned to its facing; null if it has none, models are off, or it can't be found.</summary>
    Model3DGroup? MarkerModel(MissionMarker marker)
    {
        if (marker.Look == MissionLook.None || ShowModelsBox.IsChecked != true) return null;
        missionModels ??= new ObjectModels(context.Assets, names, file => context.Assets.Model(file, archive, container));
        if (missionModels.Of(marker.Look, marker.LookName) is not { Count: > 0 } parts) return null;
        var group = new Model3DGroup
        {
            Transform = new MatrixTransform3D(LevelScene.ViewMatrix(marker.At, Matrix4x4.CreateRotationY((marker.Facing ?? 0) * MathF.PI / 180))),
        };
        foreach (ObjectPart part in parts)
        {
            if (ModelParts(part.File, archive, container, uid: part.Uid) is not { } geometry) return null;
            var into = part.Placement.IsIdentity ? group : new Model3DGroup { Transform = new MatrixTransform3D(LevelScene.ViewMatrix(part.Placement)) };
            foreach ((MeshGeometry3D mesh, Material material) in geometry) into.Children.Add(new GeometryModel3D(mesh, material) { BackMaterial = material });
            if (into != group) group.Children.Add(into);
        }
        return group;
    }

    static IEnumerable<GeometryModel3D> Leaves(Model3D model)
    {
        if (model is GeometryModel3D g) yield return g;
        else if (model is Model3DGroup group)
            foreach (Model3D child in group.Children)
                foreach (GeometryModel3D leaf in Leaves(child)) yield return leaf;
    }

    /// <summary>The mission place under a point of the view, and how far it is; null if none.</summary>
    (MissionMarker Marker, double Distance)? MissionPlaceAt(Point point)
    {
        if (missionContent is not { Content: not null } content || missionHitOf.Count == 0) return null;
        foreach (RayMeshGeometry3DHitTestResult hit in HitsAt(point, content))
            if (hit.ModelHit is GeometryModel3D g && missionHitOf.TryGetValue(g, out MissionMarker? marker)) return (marker, hit.DistanceToRayOrigin);
        return null;
    }

    /// <summary>Where a line from the camera through a point of the view meets the level (15 m ahead if nothing).</summary>
    Vector3 PointUnder(Point point)
    {
        RayMeshGeometry3DHitTestResult? first = HitsAt(point, sceneContent, relatedContent, geometryContent, terrainContent, decalContent, gridContent)
            .FirstOrDefault(hit => hit.DistanceToRayOrigin < 500);
        (Point3D origin, Vector3D direction) = camera.Ray(point, ViewArea.RenderSize);
        Point3D at = first?.PointHit ?? origin + direction * 15;
        return new Vector3((float)at.X, (float)at.Y, (float)-at.Z);
    }

    /// <summary>Picks a mission place in the view (nothing else picked): shown in the builder, its handles on it.</summary>
    void PickMissionPlace(MissionMarker marker)
    {
        if (selected != null) PickInOutliner(null);
        missionPicked = marker;
        marker.Pick?.Invoke();  // (the builder shows its objective or giver, and draws the places again)
        missionBuilder?.PlaceMoving();
        ShowMissionPick();
    }

    /// <summary>The picked mission place in the inspector's title and its handles; or nothing picked.</summary>
    void ShowMissionPick()
    {
        ShowGizmo();
        if (selected != null) return;
        if (missionPicked is not { } place)
        {
            ObjectTitle.Text = "Nothing picked";
            ObjectInfo.Text = "Click an object in the view, or pick one in the outliner.";
            return;
        }
        ObjectTitle.Text = place.Label.Length > 0 ? place.Label : "Mission place";
        string warning = place.Warning.Length > 0 ? "⚠ " + place.Warning + " " : "";
        ObjectInfo.Text = warning + (place.MoveTo == null
            ? "Part of the mission, in the Missions panel."
            : "Mission place: drag the arrows to move it (W)" + (place.TurnTo != null ? ", the rings to turn it (E)" : "") +
              (place.Remove != null ? "; Delete removes it" : "") + (place.Duplicate != null ? ", Ctrl+D copies it" : "") + ". Right-click for more.");
    }

    /// <summary>Whether the handles are on a mission place (not an object).</summary>
    bool MissionHandlesShown => selected == null && missionPicked?.MoveTo != null && tool is not (LevelTool.Sculpt or LevelTool.NavMesh);

    /// <summary>The handles on the picked mission place: arrows, or with the turn tool rings (only around Y counts) for one that turns.</summary>
    bool ShowMissionGizmo()
    {
        if (!MissionHandlesShown) return false;
        MissionMarker place = missionPicked!;
        LevelTool shown = tool == LevelTool.Rotate && place.TurnTo != null ? LevelTool.Rotate : LevelTool.Move;
        Point3D centre = ToView(place.At);
        gizmo.Show(shown, centre, Math.Max(0.2, (camera.Position - centre).Length * 0.16), hotAxis);
        return true;
    }

    bool BeginMissionDrag(Axis axis, Point point)
    {
        if (missionPicked is not { MoveTo: not null } place) return false;
        bool turning = tool == LevelTool.Rotate && place.TurnTo != null;
        if (turning && axis != Axis.Y) return false;  // a facing turns around Y only
        double? start = turning ? AngleAround(point, axis, place.At) : AlongAxis(point, axis, place.At);
        if (start == null) return false;
        drag = Drag.Handle;
        missionDragging = true;
        hotAxis = axis;
        missionDragStart = place.At;
        missionFacingStart = place.Facing ?? 0;
        dragStartParameter = start.Value;
        ShowGizmo();
        return true;
    }

    void DragMissionPlace(Point point)
    {
        if (missionPicked is not { MoveTo: { } moveTo } place || hotAxis is not Axis axis) return;
        if (tool == LevelTool.Rotate && place.TurnTo is { } turnTo)
        {
            if (AngleAround(point, axis, missionDragStart) is not double angle) return;
            double by = angle - dragStartParameter;
            while (by > Math.PI) by -= 2 * Math.PI;
            while (by < -Math.PI) by += 2 * Math.PI;
            if (Snapping) by = Math.Round(by / AngleStep) * AngleStep;
            float facing = (float)((missionFacingStart + by * 180 / Math.PI) % 360);
            turnTo(facing < 0 ? facing + 360 : facing);
        }
        else
        {
            if (AlongAxis(point, axis, missionDragStart) is not double along) return;
            double by = along - dragStartParameter;
            if (Snapping) by = Math.Round(by / GridSize) * GridSize;
            moveTo(missionDragStart + Gizmo.GameDirection(axis) * (float)by);
        }
        missionBuilder?.PlaceMoving();
    }

    void EndMissionDrag()
    {
        drag = Drag.None;
        missionDragging = false;
        // A squad or giver let go near the nav mesh is put on it (where the game would put their people).
        if (missionPicked is { OnNavMesh: true, MoveTo: { } moveTo } place && tool != LevelTool.Rotate &&
            ((IMissionLevel)this).MissionNavNearest(place.At) is { } on && on.Distance is > 0.3f and < 12)
            moveTo(on.Point + new Vector3(0, 0.3f, 0));
        missionBuilder?.PlaceChanged();
        ShowMissionPick();
    }

    // ---- Grabbing a place: pressed on one and dragged, it follows the ground (or whatever is) under the mouse, keeping how
    // high above it it was; let go, people are put on the nav mesh. (A press without a drag picks it, as a click.)
    (MissionMarker Marker, Vector3 Grip)? missionGrab;
    bool missionGrabbing;

    bool BeginMissionGrab(Point point)
    {
        missionGrab = null;
        missionGrabbing = false;
        if (tool is LevelTool.Sculpt or LevelTool.NavMesh) return false;
        if (MissionPlaceInFront(point) is not { MoveTo: not null } marker) return false;
        missionGrab = (marker, marker.At - PointUnder(point));
        return true;
    }

    /// <summary>The mission place under a point of the view, unless an object of the level is in front of it (as a click would pick).</summary>
    MissionMarker? MissionPlaceInFront(Point point)
    {
        if (MissionPlaceAt(point) is not { } hit) return null;
        double nearest = HitsAt(point, sceneContent, relatedContent, geometryContent, terrainContent).Select(h => h.DistanceToRayOrigin).DefaultIfEmpty(double.MaxValue).First();
        return hit.Distance <= nearest + 0.5 ? hit.Marker : null;
    }

    // ---- With the controller: the reticle on a place works as on an object (A grabs it, X copies, Y removes, the D-pad turns
    // it); a held place follows the ground under the reticle (RT and the right stick turn it; A lets go, B puts it back, Y
    // removes it). Y on nothing opens the mission's Add menu, chosen with the D-pad or left stick.
    MissionMarker? padPlaceTarget;
    bool padCarryingPlace;
    Vector3 padPlaceGrip, padPlaceStart;
    float? padPlaceFacingStart;
    System.Windows.Controls.ContextMenu? padMenu;

    /// <summary>A button on the place the reticle is on; true if it was taken (the objects' buttons not looked at).</summary>
    bool PadPlace(MissionMarker place, PadButtons pressed)
    {
        ShowReticle(place.MoveTo != null ? ReticleLook.OnObject : ReticleLook.OnLocked, null);
        PadTargetText.Text = (place.Label.Length > 0 ? place.Label : "Mission place") + (place.Warning.Length > 0 ? "  ⚠ " + place.Warning : "");
        PadTargetLabel.Visibility = Visibility.Visible;
        if (pressed.HasFlag(PadButtons.A))
        {
            PickMissionPlace(place);
            if (missionPicked is { MoveTo: not null } held)
            {
                padCarryingPlace = true;
                padPlaceStart = held.At;
                padPlaceFacingStart = held.Facing;
                padPlaceGrip = held.At - PointUnder(ViewMiddle);
                missionDragging = true;
            }
            return true;
        }
        if (pressed.HasFlag(PadButtons.X) && place.Duplicate != null)
        {
            PickMissionPlace(place);
            MissionPlaceKey(duplicate: true);
            return true;
        }
        if (pressed.HasFlag(PadButtons.Y) && place.Remove != null)
        {
            PickMissionPlace(place);
            MissionPlaceKey(duplicate: false);
            padPlaceTarget = null;
            return true;
        }
        if ((pressed.HasFlag(PadButtons.DpadLeft) || pressed.HasFlag(PadButtons.DpadRight)) && place.TurnTo != null)
        {
            PickMissionPlace(place);
            if (missionPicked is { TurnTo: { } turnTo } picked)
            {
                turnTo(((picked.Facing ?? 0) + (pressed.HasFlag(PadButtons.DpadLeft) ? 15 : -15) + 360) % 360);
                missionBuilder?.PlaceChanged();
            }
            return true;
        }
        if (pressed.HasFlag(PadButtons.DpadDown)) { PickMissionPlace(place); return true; }
        return false;
    }

    void PadHoldingPlace(PadState state, PadButtons pressed, DateTime now, float seconds, bool manipulating)
    {
        if (missionPicked is not { MoveTo: { } moveTo } held) { padCarryingPlace = false; missionDragging = false; return; }
        ShowReticle(ReticleLook.Holding, null);
        PadTargetText.Text = held.Label.Length > 0 ? held.Label : "Mission place";
        PadTargetLabel.Visibility = Visibility.Visible;
        if (pressed.HasFlag(PadButtons.A)) { DropHeldPlace(); return; }
        if (pressed.HasFlag(PadButtons.B))
        {
            moveTo(padPlaceStart);
            if (padPlaceFacingStart is float facing) held.TurnTo?.Invoke(facing);
            padCarryingPlace = false;
            missionDragging = false;
            missionBuilder?.PlaceChanged();
            ShowMissionPick();
            return;
        }
        if (pressed.HasFlag(PadButtons.Y) && held.Remove != null)
        {
            padCarryingPlace = false;
            missionDragging = false;
            MissionPlaceKey(duplicate: false);
            return;
        }
        if (pressed.HasFlag(PadButtons.DpadUp)) ToggleSnap();
        // Turning: the D-pad by 15°, or RT held and the right stick.
        if (held.TurnTo is { } turnTo)
        {
            float facing = held.Facing ?? 0;
            if (pressed.HasFlag(PadButtons.DpadLeft)) facing += 15;
            if (pressed.HasFlag(PadButtons.DpadRight)) facing -= 15;
            if (manipulating)
            {
                if (Snapping) facing -= 15 * StickSteps(state.RightX, now);
                else facing -= state.RightX * 90 * seconds;
            }
            if (facing != (held.Facing ?? 0)) turnTo((facing % 360 + 360) % 360);
        }
        Vector3 to = PointUnder(ViewMiddle) + padPlaceGrip;
        if (Snapping)
        {
            float step = (float)GridSize;
            to = new Vector3(MathF.Round(to.X / step) * step, to.Y, MathF.Round(to.Z / step) * step);
        }
        moveTo(to);
        missionBuilder?.PlaceMoving();
        ShowGizmo();
    }

    /// <summary>Lets go of the place held with the controller (people put on the nav mesh).</summary>
    void DropHeldPlace()
    {
        padCarryingPlace = false;
        EndMissionDrag();
    }

    /// <summary>The mission's Add menu at the reticle, worked with the controller (as the right-click menu).</summary>
    void OpenMissionMenuFromPad()
    {
        if (missionBuilder == null)
        {
            context.Log("Controller: open the Missions panel (Game > Missions...) to add a mission's squads, vehicles and areas here.");
            return;
        }
        Point middle = ViewMiddle;
        var menu = new System.Windows.Controls.ContextMenu();
        missionBuilder.FillViewMenu(menu, PointUnder(middle), null);
        if (!menu.Items.OfType<System.Windows.Controls.MenuItem>().Any(m => m.IsEnabled)) return;
        menu.PlacementTarget = ViewArea;
        menu.Placement = System.Windows.Controls.Primitives.PlacementMode.Relative;
        menu.HorizontalOffset = middle.X;
        menu.VerticalOffset = middle.Y;
        menu.Closed += (_, _) => { if (padMenu == menu) padMenu = null; ViewArea.Focus(); };
        padMenu = menu;
        menu.IsOpen = true;
        StepMissionMenu(1, fromStart: true);
    }

    void PadMissionMenu(PadState state, PadButtons pressed, DateTime now)
    {
        ShowReticle(ReticleLook.Free, null);
        if (padMenu == null) return;
        if (pressed.HasFlag(PadButtons.B) || pressed.HasFlag(PadButtons.Y)) { padMenu.IsOpen = false; return; }
        if (pressed.HasFlag(PadButtons.A))
        {
            if (padMenu.Items.OfType<System.Windows.Controls.MenuItem>().FirstOrDefault(m => m.IsHighlighted && m.IsEnabled) is { } chosen)
            {
                padMenu.IsOpen = false;
                chosen.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.MenuItem.ClickEvent));
            }
            return;
        }
        int step = Repeats(state, pressed, PadButtons.DpadDown, now) ? 1 : Repeats(state, pressed, PadButtons.DpadUp, now) ? -1 : -StickSteps(state.LeftY, now, 0.3, 0.1);
        if (step != 0) StepMissionMenu(step);
    }

    /// <summary>Moves the controller's choice in the mission's Add menu (titles skipped).</summary>
    void StepMissionMenu(int by, bool fromStart = false)
    {
        if (padMenu == null) return;
        var choices = padMenu.Items.OfType<System.Windows.Controls.MenuItem>().Where(m => m.IsEnabled).ToList();
        if (choices.Count == 0) return;
        int now = fromStart ? -1 : choices.FindIndex(m => m.IsHighlighted || m.IsKeyboardFocused);
        int next = now < 0 ? (by > 0 ? 0 : choices.Count - 1) : Math.Clamp(now + by, 0, choices.Count - 1);
        // (Focused, a menu item is highlighted; shown once the menu has laid out.)
        System.Windows.Controls.MenuItem item = choices[next];
        Dispatcher.BeginInvoke(new Action(() => item.Focus()), System.Windows.Threading.DispatcherPriority.Loaded);
    }

    void GrabMissionPlace(Point point)
    {
        if (missionGrab is not { } grab) return;
        if (!missionGrabbing)
        {
            missionGrabbing = true;
            missionDragging = true;  // (the drop is as a handle drag's: see EndMissionDrag)
            PickMissionPlace(grab.Marker);
        }
        if (missionPicked is not { MoveTo: { } moveTo }) return;
        Vector3 to = PointUnder(point) + grab.Grip;
        if (Snapping)
        {
            float step = (float)GridSize;
            to = new Vector3(MathF.Round(to.X / step) * step, to.Y, MathF.Round(to.Z / step) * step);
        }
        moveTo(to);
        missionBuilder?.PlaceMoving();
        ShowGizmo();
    }

    void EndMissionGrab()
    {
        missionGrab = null;
        missionGrabbing = false;
        EndMissionDrag();
    }

    /// <summary>Delete and Ctrl+D on the picked mission place; true if one was picked to do it to.</summary>
    bool MissionPlaceKey(bool duplicate)
    {
        if (selected != null || missionPicked is not { } place) return false;
        Action? act = duplicate ? place.Duplicate : place.Remove;
        if (act == null) return true;
        act();
        if (!duplicate) missionPicked = null;
        missionBuilder?.PlaceChanged();
        ShowMissionPick();
        return true;
    }

    /// <summary>A right click (without moving): what can be added to the mission there, and done to the place under it.</summary>
    void ShowMissionMenu(Point point)
    {
        if (missionBuilder == null) return;  // (the Missions panel not used with this level)
        MissionMarker? place = MissionPlaceAt(point)?.Marker;
        var menu = new System.Windows.Controls.ContextMenu();
        missionBuilder.FillViewMenu(menu, PointUnder(point), place);
        menu.Items.Add(new System.Windows.Controls.Separator());
        var open = new System.Windows.Controls.MenuItem { Header = "Show the Missions panel" };
        open.Click += (_, _) => context.ShowPanel?.Invoke("missions");
        menu.Items.Add(open);
        menu.PlacementTarget = ViewArea;
        menu.Placement = System.Windows.Controls.Primitives.PlacementMode.MousePoint;
        menu.IsOpen = true;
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
