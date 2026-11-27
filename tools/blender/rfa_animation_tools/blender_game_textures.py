"""The game's textures in Blender: a list of every texture the game's archives hold (made once, kept in Blender's
config folder), a search field for each texture slot of a material (colour, normal map, shine) and a button for an
image file of your own.

Picking one of the game's textures loads it into Blender (from its .gpeg_pc, as a DDS) and wires it into the
material's Principled BSDF as any image would be, so the viewport shows it. The image is marked with where it came
from (rfa_game_texture, rfa_game_archive, rfa_game_peg), and the exporters copy that texture's data as the game
stores it into the object's own texture file (blender_vehicle._Materials): nothing is converted, and the object
doesn't depend on the level having the game's texture file loaded. An image file of your own is wired in the same
way, unmarked, and is converted when the object is exported.

The list covers the textures in the archives' own texture files (the precache archives hold the world's: buildings,
props, ground). Those inside the levels' containers aren't listed.
"""

import glob
import json
import os

import bpy

from . import blender_io as bio
from . import rfa_formats as rf

SLOTS = (("diffuse", "Colour", "Base Color"), ("normal", "Normal Map", "Normal"), ("specular", "Shine", "Specular"))
INDEX_VERSION = 1


def _game_folder(context):
    return bpy.path.abspath(context.preferences.addons[__package__].preferences.game_folder)


def _config_dir():
    d = bpy.utils.user_resource("CONFIG", path="rfa_animation_tools", create=True)
    return d


def _index_path():
    return os.path.join(_config_dir(), "game_textures.json")


_index = None  # {"folder", "version", "textures": {lower name: [name, archive, peg, width, height, format]}}


def index(context=None):
    """The texture list, read from the config folder (None if it hasn't been made for this game folder)."""
    global _index
    folder = _game_folder(context or bpy.context).lower()
    if _index is not None and _index.get("folder") == folder:
        return _index
    try:
        with open(_index_path(), "r", encoding="utf-8") as f:
            data = json.load(f)
        if data.get("version") == INDEX_VERSION and data.get("folder") == folder:
            _index = data
            return _index
    except (OSError, ValueError):
        pass
    return None


def _archives(game_folder):
    out = []
    for pattern in (r"build\pc\cache\*.vpp_pc", r"build\*\pc\cache\*.vpp_pc"):
        for path in sorted(glob.glob(os.path.join(game_folder, *pattern.split("\\")))):
            out.append(os.path.relpath(path, game_folder).replace("/", "\\"))
    return out


def build_index(context, progress=None):
    """Reads every texture file in the game's archives (their headers only) and keeps the list. Returns its size."""
    global _index
    game_folder = _game_folder(context)
    textures = {}
    archives = _archives(game_folder)
    if not archives:
        raise ValueError(f"no archives in {game_folder}\\build\\pc\\cache (set the game folder in the add-on's preferences)")
    for k, rel in enumerate(archives):
        if progress:
            progress(k, len(archives))
        try:
            pf = rf.Packfile.open(os.path.join(game_folder, *rel.split("\\")))
        except (OSError, ValueError):
            continue
        for name in pf.names():
            if not name.lower().endswith((".cpeg_pc", ".cvbm_pc")):
                continue
            try:
                peg = rf.PegFile(pf.read(name), b"")
            except (ValueError, KeyError, Exception):
                continue
            for t in peg.textures:
                key = t.name.lower()
                if key not in textures:
                    textures[key] = [t.name, rel, name, t.width, t.height, t.format]
    _index = {"version": INDEX_VERSION, "folder": game_folder.lower(), "textures": textures}
    with open(_index_path(), "w", encoding="utf-8") as f:
        json.dump(_index, f)
    return len(textures)


def _data_file(peg_name):
    low = peg_name.lower()
    if low.endswith(".cpeg_pc"):
        return peg_name[:-8] + ".gpeg_pc"
    if low.endswith(".cvbm_pc"):
        return peg_name[:-8] + ".gvbm_pc"
    raise ValueError(f"{peg_name} isn't a texture header file")


def read_texture(game_folder, archive, peg_name, texture):
    """(PegFile, PegTexture) of one of the game's textures."""
    pf = bio.GameFiles.archive(game_folder, archive)
    if pf is None:
        raise ValueError(f"the game has no {archive}")
    peg = rf.PegFile(pf.read(peg_name), pf.read(_data_file(peg_name)))
    t = peg.find(texture)
    if t is None:
        raise ValueError(f"{peg_name} has no {texture}")
    return peg, t


def raw(game_folder, img):
    """(name, width, height, format, flags, mips, data) of the game texture an image is marked with."""
    peg, t = read_texture(game_folder, img["rfa_game_archive"], img["rfa_game_peg"], img["rfa_game_texture"])
    return t.name, t.width, t.height, t.format, t.flags, t.mips, bytes(peg.data[t.offset:t.offset + t.size])


def load_image(context, name):
    """A Blender image of one of the game's textures (made once, packed into the .blend), marked with where it is."""
    for img in bpy.data.images:
        if img.get("rfa_game_texture", "").lower() == name.lower():
            return img
    idx = index(context)
    entry = idx["textures"].get(name.lower()) if idx else None
    if entry is None:
        raise ValueError(f"{name} isn't in the list of the game's textures (Find the Game's Textures again?)")
    tname, archive, peg_name = entry[0], entry[1], entry[2]
    game_folder = _game_folder(context)
    peg, t = read_texture(game_folder, archive, peg_name, tname)
    folder = os.path.join(_config_dir(), "texture_cache")
    os.makedirs(folder, exist_ok=True)
    stem = os.path.splitext(tname)[0]
    path = os.path.join(folder, stem + ".dds")
    with open(path, "wb") as f:
        f.write(peg.dds(t))
    img = bpy.data.images.load(path, check_existing=False)
    img.name = tname
    try:
        img.pack()
    except RuntimeError:
        pass
    img["rfa_game_texture"] = tname
    img["rfa_game_archive"] = archive
    img["rfa_game_peg"] = peg_name
    return img


# ---------------------------------------------------------------- wiring an image into a material


def _bsdf(mat):
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    bsdf = next((n for n in nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        bsdf = nodes.new("ShaderNodeBsdfPrincipled")
        out = next((n for n in nodes if n.type == "OUTPUT_MATERIAL"), None) or nodes.new("ShaderNodeOutputMaterial")
        mat.node_tree.links.new(bsdf.outputs[0], out.inputs[0])
    return bsdf


def _socket(bsdf, slot):
    if slot == "specular":
        return bsdf.inputs.get("Specular IOR Level") or bsdf.inputs.get("Specular")
    return bsdf.inputs[dict((s, n) for s, _, n in SLOTS)[slot]]


def wire(mat, slot, img):
    """Puts an image in a material's slot (an image node labelled "RFA <slot>", reused if there)."""
    bsdf = _bsdf(mat)
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    label = f"RFA {slot}"
    node = next((n for n in nodes if n.type == "TEX_IMAGE" and n.label == label), None)
    if node is None:
        node = nodes.new("ShaderNodeTexImage")
        node.label = label
        node.location = (bsdf.location.x - 600, bsdf.location.y - 300 * [s for s, _, _ in SLOTS].index(slot))
    node.image = img
    if slot != "diffuse":
        try:
            img.colorspace_settings.name = "Non-Color"
        except TypeError:
            pass
    sock = _socket(bsdf, slot)
    for l in list(sock.links):
        links.remove(l)
    if slot == "normal":
        nm = next((n for n in nodes if n.type == "NORMAL_MAP" and n.label == "RFA normal"), None)
        if nm is None:
            nm = nodes.new("ShaderNodeNormalMap")
            nm.label = "RFA normal"
            nm.location = (bsdf.location.x - 250, bsdf.location.y - 300)
        links.new(node.outputs["Color"], nm.inputs["Color"])
        links.new(nm.outputs["Normal"], sock)
    else:
        links.new(node.outputs["Color"], sock)


def unwire(mat, slot):
    if not mat.use_nodes or mat.node_tree is None:
        return
    nodes = mat.node_tree.nodes
    for n in [n for n in nodes if n.label in (f"RFA {slot}",) or (slot == "normal" and n.label == "RFA normal")]:
        nodes.remove(n)


def slot_image(mat, slot):
    """The image in a material's slot (any image node feeding it), or None."""
    if mat is None or not mat.use_nodes or mat.node_tree is None:
        return None
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return None
    from . import blender_vehicle as bv
    img, _ = bv._upstream_image(_socket(bsdf, slot))
    return img


# ---------------------------------------------------------------- the material's search fields


def _search(self, context, edit_text):
    idx = index(context)
    if idx is None:
        return ["(click Find the Game's Textures first)"]
    words = edit_text.lower().split()
    out = []
    for key, e in idx["textures"].items():
        if all(w in key for w in words):
            out.append(e[0])
            if len(out) >= 400:
                break
    return sorted(out, key=str.lower)


def _picked(slot):
    def update(self, context):
        name = getattr(self, f"rfa_tex_{slot}")
        if not name or name.startswith("("):
            return
        try:
            img = load_image(context, name)
        except Exception as ex:
            print("RFA Animation Tools: couldn't load", name, ex)
            return
        wire(self, slot, img)
    return update


def _props():
    for slot, label, _ in SLOTS:
        setattr(bpy.types.Material, f"rfa_tex_{slot}", bpy.props.StringProperty(
            name=label, description=f"One of the game's textures as this material's {label.lower()} "
                                    f"(type part of its name: rock, metal, _di for colour, _nm for normal maps)",
            search=_search, update=_picked(slot)))


def _unprops():
    for slot, _, _ in SLOTS:
        if hasattr(bpy.types.Material, f"rfa_tex_{slot}"):
            delattr(bpy.types.Material, f"rfa_tex_{slot}")


# ---------------------------------------------------------------- buttons


def _target_material(context):
    """The material the texture fields work on: the active object's active material (a destructible kit's root:
    its first piece's)."""
    o = context.active_object
    if o is None:
        return None
    if o.type != "MESH":
        from . import blender_chunk as bch
        root = bch.kit_root(o)
        pieces = bch.pieces_of(root) if root is not None else []
        o = pieces[0] if pieces else None
        if o is None:
            return None
    return o.active_material


class RFA_OT_textures_find(bpy.types.Operator):
    """Make the list of the game's textures (reads every archive's texture files once; takes a minute)"""
    bl_idname = "rfa.textures_find"
    bl_label = "Find the Game's Textures"

    def execute(self, context):
        wm = context.window_manager
        wm.progress_begin(0, 100)
        try:
            n = build_index(context, lambda k, total: wm.progress_update(int(100 * k / max(1, total))))
        except Exception as ex:
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        finally:
            wm.progress_end()
        self.report({"INFO"}, f"{n} of the game's textures found")
        return {"FINISHED"}


class RFA_OT_texture_file(bpy.types.Operator):
    """Use an image file of your own in this slot (converted for the game when the object is exported)"""
    bl_idname = "rfa.texture_file"
    bl_label = "Image File"
    bl_options = {"REGISTER", "UNDO"}

    slot: bpy.props.StringProperty(options={"HIDDEN"})
    filepath: bpy.props.StringProperty(subtype="FILE_PATH")
    filter_image: bpy.props.BoolProperty(default=True, options={"HIDDEN"})
    filter_folder: bpy.props.BoolProperty(default=True, options={"HIDDEN"})

    @classmethod
    def poll(cls, context):
        return _target_material(context) is not None

    def invoke(self, context, event):
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        mat = _target_material(context)
        try:
            img = bpy.data.images.load(self.filepath, check_existing=True)
        except RuntimeError as ex:
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        wire(mat, self.slot, img)
        setattr(mat, f"rfa_tex_{self.slot}", "")
        self.report({"INFO"}, f"{mat.name}: {img.name} as its {self.slot}")
        return {"FINISHED"}


class RFA_OT_texture_clear(bpy.types.Operator):
    """Take the texture out of this slot"""
    bl_idname = "rfa.texture_clear"
    bl_label = "Clear"
    bl_options = {"REGISTER", "UNDO"}

    slot: bpy.props.StringProperty(options={"HIDDEN"})

    @classmethod
    def poll(cls, context):
        return _target_material(context) is not None

    def execute(self, context):
        mat = _target_material(context)
        unwire(mat, self.slot)
        setattr(mat, f"rfa_tex_{self.slot}", "")
        return {"FINISHED"}


class RFA_OT_material_add(bpy.types.Operator):
    """Give the pieces (those without one) a new material to put textures on"""
    bl_idname = "rfa.material_add"
    bl_label = "Add a Material"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        from . import blender_chunk as bch
        o = context.active_object
        root = bch.kit_root(o) if o is not None else None
        objs = bch.pieces_of(root) if root is not None else [o for o in context.selected_objects if o.type == "MESH"]
        if not objs:
            self.report({"ERROR"}, "Select a destructible kit or meshes")
            return {"CANCELLED"}
        mat = bpy.data.materials.new((root["rfa_chunk"] if root is not None else objs[0].name) + " material")
        _bsdf(mat)
        for p in objs:
            if not p.data.materials:
                p.data.materials.append(mat)
            elif p.active_material is None:
                p.active_material = mat
        if o is not None and o.type == "MESH" and o.active_material is None:
            o.active_material = mat
        return {"FINISHED"}


def draw_textures(layout, context):
    """The texture fields for the material _target_material finds (drawn in the destructible objects' panel)."""
    mat = _target_material(context)
    box = layout.box()
    head = box.row()
    head.label(text=f"Textures: {mat.name}" if mat else "Textures", icon="TEXTURE")
    if mat is None:
        box.operator(RFA_OT_material_add.bl_idname, icon="MATERIAL")
        return
    idx = index(context)
    if idx is None:
        box.operator(RFA_OT_textures_find.bl_idname, icon="VIEWZOOM")
    for slot, label, _ in SLOTS:
        col = box.column(align=True)
        img = slot_image(mat, slot)
        game = img is not None and "rfa_game_texture" in img
        col.label(text=f"{label}: " + (f"{img.name} (the game's)" if game else f"{img.name} (your image)" if img else "none"))
        row = col.row(align=True)
        row.prop(mat, f"rfa_tex_{slot}", text="", icon="VIEWZOOM")
        op = row.operator(RFA_OT_texture_file.bl_idname, text="", icon="FILEBROWSER")
        op.slot = slot
        op = row.operator(RFA_OT_texture_clear.bl_idname, text="", icon="X")
        op.slot = slot
    if idx is not None:
        box.operator(RFA_OT_textures_find.bl_idname, text=f"Find Again ({len(idx['textures'])} listed)", icon="FILE_REFRESH")


classes = (RFA_OT_textures_find, RFA_OT_texture_file, RFA_OT_texture_clear, RFA_OT_material_add)


def register():
    for c in classes:
        bpy.utils.register_class(c)
    _props()


def unregister():
    _unprops()
    for c in reversed(classes):
        bpy.utils.unregister_class(c)
