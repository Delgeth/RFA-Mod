using System.IO;
using RfaFormats;
using RfaFormats.Textures;

namespace RfaEditor;

/// <summary>
/// A custom mission's thumbnail in the game's interface pictures, as the campaign's ui_mission_04 is: a picture container
/// of its own beside interface.vpp_pc (overrides\build\pc\cache\ui_mission_rfa_&lt;mission&gt;.str2_pc, a cvbm/gvbm pair in
/// ui_mission_04's size and format), listed in ui_images.asm_pc as that one is (New level makes its menu pictures the same
/// way). The mission's row names it (MissionPack.ThumbnailImage), and the save and load screens show it beside its saves.
/// </summary>
static class MissionPictures
{
    const string Cache = @"build\pc\cache\";
    const string Interface = Cache + "interface.vpp_pc";
    const string Template = "ui_mission_04";

    /// <summary>Makes (or makes again) the picture <paramref name="image"/> from a picture file. Returns a line for the log.</summary>
    public static string Make(Workspace workspace, string image, string pictureFile)
    {
        Packfile ui = workspace.Archive(Interface);
        if (ui.Find(Template + ".str2_pc") is not { } templateEntry) throw new InvalidDataException($"interface.vpp_pc has no {Template}.str2_pc");
        Packfile templateContainer = Packfile.FromBytes(templateEntry.Name, ui.Read(templateEntry));
        byte[] header = templateContainer.Read(templateContainer.Find(Template + ".cvbm_pc") ?? throw new InvalidDataException($"{Template} has no texture"));
        byte[] data = templateContainer.Read(templateContainer.Find(Template + ".gvbm_pc") ?? throw new InvalidDataException($"{Template} has no texture data"));
        PegFile peg = PegFile.Read(header, data);
        PegTexture texture = peg.Textures[0];
        RgbaImage pixels = NewLevel.LoadPicture(pictureFile, texture.Width, texture.Height);
        (byte[] newHeader, byte[] newData) = peg.Single(texture, image + ".tga", texture.MipLevels);
        PegFile made = PegFile.Read(newHeader, newData);
        newData = made.WithTextureData(made.Textures[0], TextureCodec.EncodeWithMips(texture.Format, pixels, texture.MipLevels));
        byte[] bytes = Packfile.CreateContainer([(image + ".cvbm_pc", newHeader), (image + ".gvbm_pc", newData)]);
        string containerPath = Path.Combine(workspace.OverridesFolder, Cache, image + ".str2_pc");
        Directory.CreateDirectory(Path.GetDirectoryName(containerPath)!);
        File.WriteAllBytes(containerPath, bytes);

        // Listed as the template is (in place of an older one of the same name).
        AsmFile list = AsmFile.Read(workspace.Read(Interface, "ui_images.asm_pc"));
        AsmContainer like = list.Containers.First(c => c.Name.Equals(Template, StringComparison.OrdinalIgnoreCase));
        list.Containers.RemoveAll(c => c.Name.Equals(image, StringComparison.OrdinalIgnoreCase));
        var container = Packfile.FromBytes(image + ".str2_pc", bytes);
        var entry = new AsmContainer { Name = image, Type = like.Type, Flags = like.Flags, DataOffset = (uint)container.DataStart, CompressedSize = container.CompressedDataSize };
        entry.Sizes.AddRange(container.Entries.Select(e => (int)e.Size));
        AsmPrimitive p = like.Primitives[0];
        entry.Primitives.Add(new AsmPrimitive
        {
            Name = image + ".cvbm_pc", Type = p.Type, Allocator = p.Allocator, Flags = p.Flags, SplitIndex = p.SplitIndex,
            HeaderSize = newHeader.Length, DataSize = newData.Length,
        });
        list.Containers.Add(entry);
        workspace.WriteOverride(Interface, "ui_images.asm_pc", list.ToBytes());
        return $"{image} ({texture.Width} × {texture.Height}, from {Path.GetFileName(pictureFile)})";
    }
}
