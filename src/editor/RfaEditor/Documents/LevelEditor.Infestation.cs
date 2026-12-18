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
}
