using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// A mission's own objects: zone objects placed with the level editor (barricades, crates, cover, lights, effects, chunks...)
// that are there only while the mission is on. While the level is open they are in its zone as mission objects (handles
// 0xFFFD....), edited as any object; the builder keeps them with their missions (CustomMission.Objects) when it saves, and
// Build pack puts them into the missions' layers.
sealed partial class MissionBuilder
{
    /// <summary>Which mission each mission object in the open zone is (by its handle there).</summary>
    readonly Dictionary<uint, CustomMission> objectOwner = [];
    string objectsSignature = "";
    int nextShown;

    /// <summary>This level's missions' objects put into the open zone (once, as the builder is made).</summary>
    void LoadObjects()
    {
        foreach (CustomMission m in list.Missions.Where(OnThisLevel))
        {
            if (m.Objects.Count == 0) continue;
            IReadOnlyList<uint> handles = level.MissionPutObjects(m.Objects);
            foreach (uint h in handles) objectOwner[h] = m;
            if (handles.Count < m.Objects.Count) level.MissionLog($"Missions: {m.Name}: {m.Objects.Count - handles.Count} of its objects couldn't be put into the level.");
        }
        objectsSignature = ObjectsSignature();
    }

    /// <summary>The mission objects as they are, to tell whether they changed.</summary>
    string ObjectsSignature()
    {
        var hash = new HashCode();
        foreach (var (handle, block) in level.MissionObjectsNow())
        {
            hash.Add(handle);
            hash.AddBytes(block);
        }
        return hash.ToHashCode().ToString();
    }

    /// <summary>Called after the level changed: if a mission's objects did, the missions are unsaved.</summary>
    public void MissionObjectsMayHaveChanged()
    {
        string now = ObjectsSignature();
        if (now == objectsSignature) return;
        objectsSignature = now;
        Changed();
        RefreshMissionRow();
        if (mission != null && objectsCount != null) objectsCount.Text = CountText(mission);
    }

    /// <summary>
    /// The objects in the zone written back into their missions: a new one (a copy of a mission's) is the picked mission's,
    /// else this level's first mission's; one gone (deleted) is gone from its mission.
    /// </summary>
    void SyncObjects()
    {
        var here = list.Missions.Where(OnThisLevel).ToList();
        if (here.Count == 0) return;
        var now = level.MissionObjectsNow();
        foreach (CustomMission m in here) m.Objects.Clear();
        CustomMission fallback = mission != null && here.Contains(mission) ? mission : here[0];
        foreach (var (handle, block) in now)
        {
            if (!objectOwner.TryGetValue(handle, out CustomMission? owner) || !here.Contains(owner)) objectOwner[handle] = owner = fallback;
            owner.Objects.Add(block);
        }
        foreach (uint gone in objectOwner.Keys.Except(now.Select(n => n.Handle)).ToList()) objectOwner.Remove(gone);
        objectsSignature = ObjectsSignature();
    }

    /// <summary>A mission's objects in the zone now (its handles).</summary>
    List<uint> OwnedHandles(CustomMission m)
    {
        var inZone = level.MissionObjectsNow().Select(n => n.Handle).ToHashSet();
        return objectOwner.Where(o => o.Value == m && inZone.Contains(o.Key)).Select(o => o.Key).Order().ToList();
    }

    TextBlock? objectsCount;

    string CountText(CustomMission m)
    {
        int count = OwnedHandles(m).Count;
        return count == 0 ? "None yet" : $"{count} object{(count == 1 ? "" : "s")}";
    }

    void ObjectsEditor(StackPanel part, CustomMission m)
    {
        part.Children.Add(Heading("Objects of its own", "Mission objects"));
        var count = new TextBlock { Text = CountText(m), VerticalAlignment = VerticalAlignment.Center };
        objectsCount = count;
        part.Children.Add(Labelled("Has", count));
        part.Children.Add(Buttons(
            MakeButton("Make the picked object the mission's", (_, _) =>
            {
                if (level.MissionTakeOrGivePicked(take: true) is { } why) { MessageBox.Show(Host, why, "Missions"); return; }
                if (level.MissionPickedObjectHandle is uint h) objectOwner[h] = m;
                MissionObjectsMayHaveChanged();
                count.Text = CountText(m);
            }),
            MakeButton("Give it back to the level", (_, _) =>
            {
                if (level.MissionTakeOrGivePicked(take: false) is { } why) { MessageBox.Show(Host, why, "Missions"); return; }
                MissionObjectsMayHaveChanged();
                count.Text = CountText(m);
            })));
        part.Children.Add(Buttons(MakeButton("Show the next one", (_, _) =>
        {
            List<uint> owned = OwnedHandles(m);
            if (owned.Count == 0) return;
            level.MissionSelectObject(owned[nextShown++ % owned.Count]);
        })));
        part.Children.Add(Note("Things that are there only while the mission is on: barricades, crates, cover, lights, effects, chunks. Add them with the " +
                               "level editor as usual (the Add list, the controller, copies), pick one and make it the mission's: from then on it's marked " +
                               "[mission] in the outliner, is moved, turned, copied and deleted like any object (a copy stays the mission's), and isn't " +
                               "saved with the level, but with the missions, and put into the mission's layers when the pack is built. On the world map " +
                               "they may stand in the zones around: each zone gets a layer of the mission's. Save the level too if one is a chunk brought " +
                               "from elsewhere (its files go into the level's containers)."));
    }
}
