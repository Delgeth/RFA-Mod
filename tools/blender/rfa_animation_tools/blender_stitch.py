"""Level geometry from any model: the selected meshes exported as a stitch piece (rfa_stitch), the kind of piece the
game builds its levels' rocks, walls, floors and caves from. The RFA-Mod level editor finds the new files in
overrides\\build\\pc\\cache\\ and lists the piece with the level geometry it can add; it is placed, moved and turned
like the level's own pieces, and saved into the level's stitch list with its files.

What is drawn is the selected meshes; what is stood on is the same meshes as triangles (a Havok mesh under a tree, as
the game's own pieces), or, if the selection holds meshes named as collision (…_col, …collision…, …_phys), those
alone (they aren't drawn). Its materials and textures are the model's (as the vehicle and destructible builders',
the game's textures picked from its list or images of your own). The piece's origin is the bottom of the drawn
meshes' middle, as the editor stands pieces on the ground.
"""

import os
import re
import struct

import bpy
from mathutils import Matrix, Vector

from . import blender_io as bio
from . import blender_vehicle as bv
from . import rfa_chunk as rc
from . import rfa_formats as rf
from . import rfa_stitch as rs

DONOR_ARCHIVES = (r"build\pc\cache\mp_precache.vpp_pc",)
DONOR = "ter_ice_dome_sm.cstch_pc"  # an ice dome: one submesh, a triangle-mesh collision (its header and object id)
# The material new pieces start from: the level shader with only a normal map, a colour and a shine (89 of the game's
# pieces), not the ice dome's, which also takes a detail map (a stand-in there hid the colour).
MATERIAL_DONOR = (r"build\pc\cache\dlc01_precache.vpp_pc", "ter_crs_grd_bsewalcap_cnr.cstch_pc")
OUT = ("overrides", "build", "pc", "cache")

# Flowing surfaces: a material of the game's whose shader slides its texture along over time (each frame its UVs plus
# frac(Time / 1000) x the material's Main_ScrollU / Main_ScrollV, Time in seconds), copied as the game has it.
FLOW_ARCHIVE = r"build\pc\cache\mp_precache.vpp_pc"
# Water: ir_ao_water, as the game's flowing puddles (ter_nat_dripflr_b: Main_Scroll 10, 11): see-through, shiny,
# reflecting, its ripple normal map (Decal1_Normal_Map, ter_nat_water_nm) sliding over the still one. 1 repeat a
# second is Main_Scroll 1000.
WATER = ("ter_nat_dripflr_b.cstch_pc", "ir_ao_water", 1000.0)
# Lava: ir_vfxmagma (the game's one: on bravo_gen_bldg_a): solid, its colour and its glow map each sliding (Main_Scroll,
# Glow_Scroll); the shader multiplies the slide by 10 (1 repeat a second is Main_Scroll 100) and reads a second UV set,
# so its pieces are written with two (28-byte vertices, as two of the game's pieces).
LAVA = ("bravo_gen_bldg_a.cchk_pc", "ir_vfxmagma", 100.0)
WATER_RIPPLES = ("ter_nat_water_nm.cvbm_pc", "ter_nat_water_nm.tga")
DECAL1_NORMAL_MAP = rf.name_hash("Decal1_Normal_Map")
COLLISION_NAMES = re.compile(r"(^|[._ -])(col|coll|collision|phys|physics)([._ -]|\d|$)", re.IGNORECASE)
MAX_VERTICES = 32767  # 16-bit indices, as the game's pieces have, over both copies of the mesh (see rfa_stitch.SECOND_MESH)


def _prefs(context):
    return context.preferences.addons[__package__].preferences


def _game_folder(context):
    return bpy.path.abspath(_prefs(context).game_folder)


def _mod_folder(context):
    p = _prefs(context)
    return bpy.path.abspath(p.mod_folder or p.game_folder)


def read_donor(game_folder):
    rel, pf = bio.GameFiles.find(game_folder, DONOR_ARCHIVES, DONOR)
    if pf is None:
        raise ValueError(f"the game has no {DONOR} (in {DONOR_ARCHIVES[0]}), the piece new ones are laid out from")
    return pf.read(DONOR)


def _meshes(objs):
    out, seen = [], set()
    stack = list(objs)
    while stack:
        o = stack.pop()
        if o.name in seen:
            continue
        seen.add(o.name)
        if o.type == "MESH" and not o.hide_render:
            out.append(o)
        stack += list(o.children)
    return out


def split_selection(objs):
    """(drawn meshes, collision meshes): collision ones by name, else the drawn ones."""
    meshes = _meshes(objs)
    col = [o for o in meshes if COLLISION_NAMES.search(o.name)]
    drawn = [o for o in meshes if o not in col]
    return drawn, (col or drawn)


class _Donor:
    def __init__(self, c):
        self.materials = rc.donor_materials(c)


def donor_materials(game_folder, donor):
    """The materials new pieces' are made from: MATERIAL_DONOR's first, else the donor's own."""
    rel, pf = bio.GameFiles.find(game_folder, (MATERIAL_DONOR[0],), MATERIAL_DONOR[1])
    c = pf.read(MATERIAL_DONOR[1]) if pf is not None else donor
    d = _Donor(c)
    plain = [m for m in d.materials if {s for s, _ in m["textures"]} == {rf.NORMAL_MAP, rf.DIFFUSE_MAP, rf.SPECULAR_MAP}]
    d.materials = plain or d.materials
    return d


def flow_materials(game_folder, flow):
    """The materials (one) a flowing piece is made from: WATER's or LAVA's, read from the game."""
    file, shader, _ = WATER if flow == "WATER" else LAVA
    rel, pf = bio.GameFiles.find(game_folder, (FLOW_ARCHIVE,), file)
    if pf is None:
        raise ValueError(f"the game has no {file} (in {FLOW_ARCHIVE}), whose {shader} material flowing pieces copy")
    d = _Donor(pf.read(file))
    d.materials = [m for m in d.materials if struct.unpack_from("<I", m["block"], 4)[0] == rf.name_hash(shader)][:1]
    if not d.materials:
        raise ValueError(f"{file} has no {shader} material")
    return d


def _scroll(speed, per_repeat):
    """Main_Scroll for a speed in repeats a second, whole (so the slide doesn't jump when the shader's frac() wraps)."""
    return round(speed * per_repeat * (10 if per_repeat < 1000 else 1)) / (10 if per_repeat < 1000 else 1)


def _flowing(context, mats, flow, speed, opacity):
    """Sets the flowing materials' slide (speed: Blender UV repeats a second, U and V: which way the texture goes) and
    what the game's material had that the user's doesn't fill: lava glows with its own colour where no glow map is
    given; water keeps the game's shine and ripples, and is as see-through as asked."""
    per = (WATER if flow == "WATER" else LAVA)[2]
    # A slide of +o shows the texture going toward -U; Blender's V is the game's upside down.
    su, sv = _scroll(-speed[0], per), _scroll(speed[1], per)
    ripples = None
    for m in mats.list:
        b = bytearray(m["block"])
        rf.set_block_constant(b, rf.name_hash("Main_ScrollU"), (su, 0, 0, 0))
        rf.set_block_constant(b, rf.name_hash("Main_ScrollV"), (sv, 0, 0, 0))
        names = dict((slot, name) for slot, name in m["textures"])
        if flow == "LAVA":
            rf.set_block_constant(b, rf.name_hash("Glow_ScrollU"), (su, 0, 0, 0))
            rf.set_block_constant(b, rf.name_hash("Glow_ScrollV"), (sv, 0, 0, 0))
            rf.set_block_constant(b, rf.name_hash("Self_Illumination"), (1.0, 0, 0, 0))
            rf.set_block_constant(b, rf.name_hash("Glow_Color"), (1.0, 1.0, 1.0, 1.0))
            for t in m["textures"]:
                if t[0] == bv.GLOW_MAP and t[1].lower().startswith("missing"):
                    t[1] = names.get(rf.DIFFUSE_MAP, t[1])
        else:
            rf.set_block_constant(b, rf.name_hash("Main_Opacity"), (float(opacity), 0, 0, 0))
            rf.set_block_constant(b, rf.name_hash("Specular_Color"), (0.0171, 0.0155, 0.0117, 0.05))
            for t in m["textures"]:
                if t[0] != DECAL1_NORMAL_MAP or not t[1].lower().startswith("missing"):
                    continue
                if ripples is None:
                    ripples = _game_texture(context, mats, *WATER_RIPPLES) or "flat-normalmap_n.tga"
                t[1] = ripples
        m["block"] = bytes(b)


def _game_texture(context, mats, peg_name, texture):
    """One of the game's textures copied into the piece's own (its name), or None."""
    from . import blender_game_textures as bgt
    try:
        peg, t = bgt.read_texture(_game_folder(context), FLOW_ARCHIVE, peg_name, texture)
    except Exception:
        return None
    if t.name.lower() not in mats.added:
        mats.textures.add_raw(t.name, t.width, t.height, t.format, t.flags, t.mips, bytes(peg.data[t.offset:t.offset + t.size]))
        mats.added.add(t.name.lower())
    return t.name


def build(context, objs, name, report=None, surface="DEFAULT", flow="NONE", speed=(0.0, 0.0), opacity=0.5):
    """(files [(name, bytes)], drawn vertex count, collision triangle count)."""
    drawn, col = split_selection(objs)
    if not drawn:
        raise ValueError("select the model's meshes (those named as collision aren't drawn)")
    pts = [o.matrix_world @ Vector(c) for o in drawn for c in o.bound_box]
    lo = Vector([min(p[a] for p in pts) for a in range(3)])
    hi = Vector([max(p[a] for p in pts) for a in range(3)])
    frame = Matrix.Translation(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))
    donor = read_donor(_game_folder(context))
    look = donor_materials(_game_folder(context), donor) if flow == "NONE" else flow_materials(_game_folder(context), flow)
    mats = bv._Materials(look, None, name, report or (lambda *a: None))
    sm = bv._submesh(context, drawn, frame, mats)
    if flow != "NONE":
        _flowing(context, mats, flow, speed, opacity)
    if not sm.positions:
        raise ValueError("the drawn meshes have no faces")
    if len(sm.positions) > MAX_VERTICES:
        raise ValueError(f"{len(sm.positions):,} vertices to draw: a piece holds at most {MAX_VERTICES:,} "
                         f"(split the model into several pieces, or lower its detail)")
    csm = sm if col is drawn else bv._submesh(context, col, frame, bv._Materials(look, None, name, lambda *a: None))
    verts, tris = rs.weld(csm.positions, [t for _, ts in csm.blocks for t in ts])
    if not tris:
        raise ValueError("the collision meshes have no faces")
    if len(verts) > 65536:
        raise ValueError(f"{len(verts):,} collision vertices: at most 65,536 (give it a simpler collision mesh, named …_col)")
    c, g = rs.build(sm, verts, tris, donor, name, materials=rc.materials_section(mats.list), surface=rs.surface_hash(surface),
                    uv_sets=2 if flow == "LAVA" else 1)
    files = [(name + ".cstch_pc", c), (name + ".gstch_pc", g)]
    if mats.textures.names():
        cpeg, gpeg = mats.textures.files()
        files += [(name + ".cpeg_pc", cpeg), (name + ".gpeg_pc", gpeg)]
    return files, len(sm.positions), len(tris)


def install(context, objs, name, report=None, surface="DEFAULT", flow="NONE", speed=(0.0, 0.0), opacity=0.5):
    files, nv, nt = build(context, objs, name, report, surface, flow, speed, opacity)
    folder = os.path.join(_mod_folder(context), *OUT)
    written = []
    for fname, data in files:
        path = os.path.join(folder, fname)
        bv._write(path, data)
        written.append(path)
    return written, nv, nt


def remove(context, name):
    folder = os.path.join(_mod_folder(context), *OUT)
    gone = []
    for ext in (".cstch_pc", ".gstch_pc", ".cpeg_pc", ".gpeg_pc"):
        path = os.path.join(folder, name + ext)
        if os.path.isfile(path):
            os.remove(path)
            gone.append(path)
    return gone


def _safe(text):
    s = re.sub(r"[^A-Za-z0-9_\-]+", "_", text).strip("_").lower()[:40] or "my_piece"
    return "lg_" + s if s.startswith("tp_") else s  # the editor keeps tp_ for its own terrain pieces


def _named(context):
    """The piece name the selection was last exported as."""
    for o in [context.active_object] + list(context.selected_objects):
        if o is not None and o.get("rfa_stitch"):
            return o["rfa_stitch"]
    return None


_SURFACE_ITEMS = [("DEFAULT", "Default", "The game's default surface (most of its level pieces)")] + \
                 [(n, n.replace("_", " "), f"Footsteps, tyres, bullet hits and dust as on {n.replace('_', ' ').lower()} "
                                            f"(rfg_effect_materials.xtbl)") for n in rs.SURFACES]


_FLOW_ITEMS = [("NONE", "Still", "The texture stays put (the game's level shader)"),
               ("WATER", "Flowing Water", "See-through, shiny water whose texture and ripples slide along (the game's "
                                          "ir_ao_water, as its flowing puddles)"),
               ("LAVA", "Flowing Lava", "Solid, glowing lava whose texture slides along (the game's ir_vfxmagma); "
                                        "its glow map is the colour texture unless the material has one")]


def _remembered(context, key, default):
    for o in [context.active_object] + list(context.selected_objects):
        if o is not None and key in o:
            return o[key]
    return default


def _surface_of(context):
    for o in [context.active_object] + list(context.selected_objects):
        if o is not None and o.get("rfa_stitch_surface"):
            return o["rfa_stitch_surface"]
    return "DEFAULT"


class RFA_OT_stitch_export(bpy.types.Operator):
    """Export the selected meshes as a piece of level geometry (a stitch piece) for the level editor"""
    bl_idname = "rfa.stitch_export"
    bl_label = "Export Selected as Level Geometry"

    name: bpy.props.StringProperty(name="Name", default="my_piece",
                                   description="The piece's name (its files' and the level editor's)")
    surface: bpy.props.EnumProperty(name="Surface", items=_SURFACE_ITEMS, default="DEFAULT",
                                    description="What it sounds and looks like to walk, drive and shoot on")
    flow: bpy.props.EnumProperty(name="Texture", items=_FLOW_ITEMS, default="NONE",
                                 description="Whether its texture slides along, as the game's water and lava")
    speed: bpy.props.FloatVectorProperty(name="Flow (U, V)", size=2, default=(0.0, 0.05), step=1, precision=3,
                                         soft_min=-1.0, soft_max=1.0,
                                         description="How fast the texture slides, in its repeats a second along the "
                                                     "UV map's U and V (the way it goes: positive is toward +U / +V)")
    opacity: bpy.props.FloatProperty(name="Opacity", default=0.5, min=0.0, max=1.0,
                                     description="How much of the water's colour shows (the game's puddles: 0.09, "
                                                 "mostly reflection)")

    @classmethod
    def poll(cls, context):
        return any(o.type == "MESH" for o in _meshes(context.selected_objects))

    def invoke(self, context, event):
        top = context.active_object or context.selected_objects[0]
        while top.parent is not None:
            top = top.parent
        self.name = _named(context) or _safe(top.name)
        if _surface_of(context) in {i[0] for i in _SURFACE_ITEMS}:
            self.surface = _surface_of(context)
        if _remembered(context, "rfa_stitch_flow", "NONE") in {i[0] for i in _FLOW_ITEMS}:
            self.flow = _remembered(context, "rfa_stitch_flow", "NONE")
        sp = _remembered(context, "rfa_stitch_flow_speed", None)
        if sp is not None and len(sp) == 2:
            self.speed = tuple(sp)
        self.opacity = float(_remembered(context, "rfa_stitch_flow_opacity", 0.5))
        return context.window_manager.invoke_props_dialog(self, width=340)

    def draw(self, context):
        drawn, col = split_selection(context.selected_objects)
        self.layout.prop(self, "name")
        self.layout.prop(self, "surface")
        self.layout.prop(self, "flow")
        if self.flow != "NONE":
            self.layout.prop(self, "speed")
            if self.flow == "WATER":
                self.layout.prop(self, "opacity")
            if self.surface == "DEFAULT":
                self.layout.label(text=f"Surface Default: sounds as {'Water' if self.flow == 'WATER' else 'Magma'}", icon="INFO")
        self.layout.label(text=f"Drawn: {len(drawn)} mesh(es)", icon="MESH_DATA")
        self.layout.label(text="Stood on: " + ("the same meshes" if col is drawn else f"{len(col)} collision mesh(es)"), icon="MOD_PHYSICS")

    def execute(self, context):
        name = _safe(self.name)
        try:
            surface = self.surface
            if surface == "DEFAULT" and self.flow != "NONE":
                surface = "Water" if self.flow == "WATER" else "Magma"
            written, nv, nt = install(context, list(context.selected_objects), name, self.report, surface, self.flow,
                                      tuple(self.speed), self.opacity)
        except Exception as ex:
            import traceback
            traceback.print_exc()
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        for o in _meshes(context.selected_objects):
            o["rfa_stitch"] = name
            o["rfa_stitch_surface"] = self.surface
            o["rfa_stitch_flow"] = self.flow
            o["rfa_stitch_flow_speed"] = list(self.speed)
            o["rfa_stitch_flow_opacity"] = self.opacity
        for p in written:
            print("RFA Animation Tools: wrote", p)
        self.report({"INFO"}, f"{name}: {nv:,} vertices drawn, {nt:,} collision triangles, {len(written)} files. In the "
                              f"level editor's level geometry as {name}")
        return {"FINISHED"}


class RFA_OT_stitch_remove(bpy.types.Operator):
    """Delete the selection's level geometry piece files from the game folder (they are permanently deleted)"""
    bl_idname = "rfa.stitch_remove"
    bl_label = "Remove Level Geometry from Game"

    @classmethod
    def poll(cls, context):
        return _named(context) is not None

    def invoke(self, context, event):
        return context.window_manager.invoke_confirm(self, event)

    def execute(self, context):
        name = _named(context)
        gone = remove(context, name)
        self.report({"INFO"}, f"{name}: {len(gone)} files deleted" if gone else f"{name}: no files to delete")
        return {"FINISHED"}


class RFA_PT_stitch(bpy.types.Panel):
    bl_label = "RFA Level Geometry"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "RFA Anim"
    bl_options = {"DEFAULT_CLOSED"}

    def draw(self, context):
        layout = self.layout
        from . import blender_chunk as bch
        if bch.kit_root(context.active_object) is not None:
            layout.label(text="A destructible kit: see RFA Destructible Objects", icon="INFO")
            return
        layout.operator(RFA_OT_stitch_export.bl_idname, icon="EXPORT")
        drawn, col = split_selection(context.selected_objects)
        if drawn:
            layout.label(text=f"{len(drawn)} drawn, " + ("collision from them" if col is drawn else f"{len(col)} collision mesh(es)"), icon="INFO")
        else:
            layout.label(text="Select a model (name meshes …_col for collision only)", icon="INFO")
        name = _named(context)
        if name:
            layout.label(text=f"Exported as {name}", icon="CHECKMARK")
            layout.operator(RFA_OT_stitch_remove.bl_idname, icon="TRASH")
        if context.active_object is not None and context.active_object.type == "MESH":
            from . import blender_game_textures as bgt
            bgt.draw_textures(layout, context)


classes = (RFA_OT_stitch_export, RFA_OT_stitch_remove, RFA_PT_stitch)


def register():
    for c in classes:
        bpy.utils.register_class(c)


def unregister():
    for c in reversed(classes):
        bpy.utils.unregister_class(c)
