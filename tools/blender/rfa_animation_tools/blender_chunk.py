"""Destructible objects from any model: a kit of pieces in Blender, built into the game's chunk files.

Make Destructible from Selected copies the selected model (its meshes; the originals are hidden, not changed) into
a kit: a root empty at the model's bottom centre and one mesh object a piece under it.
  - The model's own parts: each of its meshes a piece, or a single mesh's loose parts.
  - Cuts: the model cut into a number of pieces by planes (each cut along the piece's longest side, a little off
    the middle and a little tilted, the cut faces filled).
  - Find it: its own parts if it has two or more, else cuts.
The pieces can then be moved, joined or cut again by hand (any mesh under the root is a piece).

Export Destructible to Game builds the files (rfa_chunk): the whole object and each piece, a convex shape round
each piece, links between pieces whose boxes share a face, the material chosen (rfg_materials.xtbl: its
strength, sounds and effects), the model's materials and textures (as the vehicle builder's), and writes them as
new files in overrides\\build\\pc\\cache\\ (<name>.cchk_pc, .gchk_pc, .cpeg_pc, .gpeg_pc): the RFA-Mod level
editor finds new files there and lists the object in its Add list (type 2 letters of the name), and copies the
files into a zone when one is saved with it placed.
"""

import math
import os
import random

import bmesh
import bpy
from mathutils import Matrix, Vector

from . import blender_io as bio
from . import blender_vehicle as bv
from . import rfa_chunk as rc
from . import rfa_vehicle_import as vi

# The breakable object the files are laid out from (its header, its object id record and its materials as the
# start of each new one): a small steel cage panel of the multiplayer pack (4 pieces).
DONOR_ARCHIVES = (r"build\pc\cache\mp_precache.vpp_pc",)
DONOR = "s_cm_ind_cage_panel_med.cchk_pc"
OUT = ("overrides", "build", "pc", "cache")
MAX_PIECES = 200


def _prefs(context):
    return context.preferences.addons[__package__].preferences


def _game_folder(context):
    return bpy.path.abspath(_prefs(context).game_folder)


def _mod_folder(context):
    p = _prefs(context)
    return bpy.path.abspath(p.mod_folder or p.game_folder)


def kit_root(obj):
    while obj is not None:
        if "rfa_chunk" in obj:
            return obj
        obj = obj.parent
    return None


def pieces_of(root):
    return [o for o in root.children if o.type == "MESH" and not o.hide_render]


def read_donor(game_folder):
    rel, pf = bio.GameFiles.find(game_folder, DONOR_ARCHIVES, DONOR)
    if pf is None:
        raise ValueError(f"the game has no {DONOR} (in {DONOR_ARCHIVES[0]}), the object new ones are laid out from")
    return pf.read(DONOR)


# ---------------------------------------------------------------- pieces


def _world_mesh(context, objs):
    """A bmesh of the objects' evaluated meshes in world space (materials merged by name into one list)."""
    bm = bmesh.new()
    mats = []
    for o in objs:
        eo, me = bv._evaluated_mesh(context, o)
        try:
            me = me.copy()
            me.transform(o.matrix_world)
            if o.matrix_world.to_3x3().determinant() < 0:  # mirrored: the corners' order flips with it, the faces turn inside out
                tb = bmesh.new()
                tb.from_mesh(me)
                bmesh.ops.reverse_faces(tb, faces=tb.faces[:])
                tb.to_mesh(me)
                tb.free()
            remap = []
            for m in me.materials:
                if m not in mats:
                    mats.append(m)
                remap.append(mats.index(m))
            for f in me.polygons:
                if remap and f.material_index < len(remap):
                    f.material_index = remap[f.material_index]
            bm.from_mesh(me)
            bpy.data.meshes.remove(me)
        finally:
            eo.to_mesh_clear()
    return bm, mats


def _box(bm):
    if not bm.verts:
        return Vector(), Vector()
    lo = Vector([min(v.co[a] for v in bm.verts) for a in range(3)])
    hi = Vector([max(v.co[a] for v in bm.verts) for a in range(3)])
    return lo, hi


CAP_UV_SCALE = 0.5  # cut faces' UVs: a texture across 2 m


def _close(bm):
    """Fills every hole (each loop of edges with a face on one side only: the cut, or the model's own openings) and
    gives the new faces UVs projected along their facing. A closed piece is then turned the right way out."""
    open_edges = [e for e in bm.edges if e.is_boundary]
    if open_edges:
        before = set(bm.faces)
        try:
            bmesh.ops.holes_fill(bm, edges=open_edges, sides=0)
        except Exception:
            pass
        left = [e for e in bm.edges if e.is_boundary]
        if left:  # holes whose edges don't make a simple loop (where the model's parts cross): triangles over what's left
            try:
                bmesh.ops.triangle_fill(bm, use_beauty=True, use_dissolve=False, edges=left)
            except Exception:
                pass
        new = [f for f in bm.faces if f not in before]
        uv = bm.loops.layers.uv.active
        if uv is not None:
            for f in new:
                f.normal_update()
                n = f.normal
                a = max(range(3), key=lambda k: abs(n[k]))
                u_ax, v_ax = [k for k in range(3) if k != a]
                for loop in f.loops:
                    co = loop.vert.co
                    loop[uv].uv = (co[u_ax] * CAP_UV_SCALE, co[v_ax] * CAP_UV_SCALE)
    if bm.faces and not any(e.is_boundary for e in bm.edges):
        # Closed: each connected part's faces turned to face out (the cut faces and a mirrored or inside-out model).
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])


def _cut_in_two(bm, rnd):
    """Two halves of a bmesh, cut across its longest side (cut faces filled), or None if it is too small."""
    lo, hi = _box(bm)
    size = hi - lo
    axis = max(range(3), key=lambda a: size[a])
    if size[axis] < 0.05:
        return None
    co = lo.copy()
    co[axis] = lo[axis] + size[axis] * rnd.uniform(0.35, 0.65)
    co += Vector([(lo[a] + hi[a]) / 2 - co[a] if a != axis else 0.0 for a in range(3)])
    no = Vector((0.0, 0.0, 0.0))
    no[axis] = 1.0
    no += Vector((rnd.uniform(-1, 1), rnd.uniform(-1, 1), rnd.uniform(-1, 1))) * 0.3
    no.normalize()
    halves = []
    for outer in (True, False):
        h = bm.copy()
        r = bmesh.ops.bisect_plane(h, geom=h.verts[:] + h.edges[:] + h.faces[:], plane_co=co, plane_no=no,
                                   clear_outer=outer, clear_inner=not outer)
        _close(h)
        if len(h.faces) and len(h.verts) >= 4:
            halves.append(h)
        else:
            h.free()
    if len(halves) < 2:
        for h in halves:
            h.free()
        return None
    return halves


def cut(bm, n, seed=1):
    """The bmesh cut into about n pieces (the biggest cut first). Frees the input."""
    rnd = random.Random(seed)
    parts, done = [bm], []
    while parts and len(parts) + len(done) < n:
        parts.sort(key=lambda b: (lambda lo, hi: (hi - lo).x * (hi - lo).y * (hi - lo).z)(*_box(b)), reverse=True)
        big = parts.pop(0)
        halves = _cut_in_two(big, rnd)
        if halves is None:
            done.append(big)
            continue
        big.free()
        parts += halves
    return parts + done


def _piece_object(coll, name, bm, mats, root):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for m in mats:
        me.materials.append(m)
    me.transform(root.matrix_world.inverted())
    obj = bpy.data.objects.new(name, me)
    coll.objects.link(obj)
    obj.parent = root
    obj["rfa_chunk_piece"] = 1
    return obj


def make_kit(context, sources, name, mode="AUTO", cuts=8, material="Concrete-Normal"):
    """A kit (see above) from the selected objects. Returns (root, pieces made, how)."""
    meshes = bv._model_meshes(sources)
    left_out = vi.variants([o.name for o in meshes])
    meshes = [o for o in meshes if o.name not in left_out]
    if not meshes:
        raise ValueError("select the model's objects (meshes, or what they are under)")
    pts = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    lo = Vector([min(p[a] for p in pts) for a in range(3)])
    hi = Vector([max(p[a] for p in pts) for a in range(3)])
    origin = Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))

    coll = bpy.data.collections.new(f"{name} (destructible)")
    context.scene.collection.children.link(coll)
    root = bpy.data.objects.new(name, None)
    coll.objects.link(root)
    root.empty_display_type = "ARROWS"
    root.location = origin
    root["rfa_chunk"] = name
    root["rfa_chunk_material"] = material
    context.view_layer.update()

    # The model's own parts: each mesh, or one mesh's loose parts.
    parts = []
    if mode in ("AUTO", "PARTS"):
        if len(meshes) >= 2:
            for o in meshes:
                bm, mats = _world_mesh(context, [o])
                parts.append((o.name, bm, mats))
        else:
            o = meshes[0]
            islands = bv._islands(o.data) if len(o.data.vertices) <= 600000 else []
            if len(islands) >= 2:
                for k, faces in enumerate(islands):
                    piece_me = bv._mesh_of_faces(o.data, faces, f"{o.name} {k + 1}")
                    tmp = bpy.data.objects.new("rfa tmp", piece_me)
                    coll.objects.link(tmp)
                    tmp.matrix_world = o.matrix_world.copy()
                    context.view_layer.update()
                    bm, mats = _world_mesh(context, [tmp])
                    bpy.data.objects.remove(tmp)
                    bpy.data.meshes.remove(piece_me)
                    parts.append((f"{o.name} {k + 1}", bm, mats))
    how = "the model's own parts"
    if mode == "CUT" or (mode == "AUTO" and len(parts) < 2):
        for _, bm, _ in parts:
            bm.free()
        bm, mats = _world_mesh(context, meshes)
        parts = [(f"{name} {k + 1}", b, mats) for k, b in enumerate(cut(bm, max(2, int(cuts))))]
        how = f"cut into {len(parts)}"
    if len(parts) > MAX_PIECES:
        for _, bm, _ in parts[MAX_PIECES:]:
            bm.free()
        parts = parts[:MAX_PIECES]
    made = 0
    for pname, bm, mats in parts:
        if len(bm.verts) < 4:
            bm.free()
            continue
        _close(bm)
        _piece_object(coll, f"{name} piece {made + 1}", bm, mats, root)
        made += 1
    for o in meshes:
        o.hide_set(True)
    for o in context.selected_objects:
        o.select_set(False)
    root.select_set(True)
    context.view_layer.objects.active = root
    return root, made, how


# ---------------------------------------------------------------- building


class _Donor:
    """What the vehicle builder's materials (blender_vehicle._Materials) take from the object they start from."""

    def __init__(self, c):
        self.materials = rc.donor_materials(c)


def build(context, root, report=None):
    """(files [(name, bytes)], piece count, link count) of a kit."""
    name = root["rfa_chunk"]
    material = root.get("rfa_chunk_material", "Concrete-Normal")
    donor_c = read_donor(_game_folder(context))
    mats = bv._Materials(_Donor(donor_c), None, name, report or (lambda *a: None))
    frame = root.matrix_world
    pieces = []
    for o in sorted(pieces_of(root), key=lambda o: o.name):
        shape = bv._auto_hull(context, [o], frame, o.name)
        if shape is None:
            continue
        sm = bv._submesh(context, [o], frame, mats)
        if not sm.positions:
            continue
        pieces.append(rc.Piece(sm, shape))
    if not pieces:
        raise ValueError(f"{name} has no pieces with at least 4 vertices")
    strength = getattr(root, "rfa_chunk_strength", 1.0) or 1.0
    links = [(a, b, area * strength) for a, b, area in rc.touching(pieces)]
    c, g = rc.build(pieces, material, donor_c, materials=rc.materials_section(mats.list), links=links)
    files = [(name + ".cchk_pc", c), (name + ".gchk_pc", g)]
    if mats.textures.names():
        cpeg, gpeg = mats.textures.files()
        files += [(name + ".cpeg_pc", cpeg), (name + ".gpeg_pc", gpeg)]
    return files, len(pieces), len(links)


# What the object's pieces behave as in the game (level_objects.xtbl's generic structure entries): hit points, how hard
# they are to knock loose, whether bullets do it, weight. The level editor sets it on the placed object from the
# "<name>.rfaobject" file written beside the model. A new object used to get "Default", the table's clutter (knocked
# loose by 1 point of damage, by bullets): a whole structure burst into loose pieces at the first hit.
BEHAVIOURS = (
    ("AUTO", "From the Material", "As the game pairs its generic structures with materials (Concrete Normal: concrete_medium, ...)"),
    ("concrete_small", "Concrete, small", "50,000 hit points, knocked loose by 1, by bullets, movable by hand (clutter)"),
    ("concrete_medium", "Concrete, medium", "100,000 hit points, knocked loose by 50, by bullets"),
    ("concrete_large", "Concrete, large", "100,000 hit points, knocked loose by 100, by bullets"),
    ("metal_small", "Metal, small", "100,000 hit points, knocked loose by 1, by bullets, movable by hand"),
    ("metal_small_stronger", "Metal, small (stronger)", "100,000 hit points, knocked loose by 200, not by bullets"),
    ("metal_medium", "Metal, medium", "100,000 hit points, knocked loose by 50, not by bullets"),
    ("metal_large", "Metal, large", "100,000 hit points, knocked loose by 100, not by bullets"),
    ("composite_small", "Composite, small", "50,000 hit points, knocked loose by 1, by bullets, movable by hand"),
    ("composite_medium", "Composite, medium", "100,000 hit points, knocked loose by 5,000, not by bullets"),
    ("composite_large", "Composite, large", "100,000 hit points, knocked loose by 100, not by bullets"),
    ("cardboard_small", "Cardboard", "50,000 hit points, knocked loose by 1, by bullets"),
    ("electric_small", "Electronics", "20 hit points"),
    ("metal_invulnerable", "Invulnerable", "Never breaks"),
    ("Default", "Clutter (the game's Default)", "50 hit points, knocked loose by 1, by bullets, movable by hand: bursts at a touch"),
)
BY_MATERIAL = {"Concrete-Weak": "concrete_small", "Concrete-Normal": "concrete_medium", "Concrete-Strong": "concrete_large",
               "Stone-Normal": "concrete_large", "Stone-StrongLight": "concrete_large", "Steel-Weak": "metal_small_stronger",
               "Steel-Normal": "metal_medium", "Steel-StrongLight": "metal_medium", "Steel-Strong": "metal_large",
               "Steel-SuperStrong": "metal_large", "Composite-Weak": "composite_small", "Composite-Normal": "composite_medium",
               "Composite-Strong": "composite_large", "Cardboard-Weak": "cardboard_small", "Electronics-Weak": "electric_small",
               "Indestructo": "metal_invulnerable"}


def behaviour(root):
    chosen = getattr(root, "rfa_chunk_behaviour", "AUTO")
    if chosen != "AUTO":
        return chosen
    return BY_MATERIAL.get(root.get("rfa_chunk_material", "Concrete-Normal"), "concrete_medium")


def install(context, root, report=None):
    files, n, nl = build(context, root, report)
    files = list(files) + [(root["rfa_chunk"] + ".rfaobject", f"props={behaviour(root)}\n".encode("ascii"))]
    folder = os.path.join(_mod_folder(context), *OUT)
    written = []
    for fname, data in files:
        path = os.path.join(folder, fname)
        bv._write(path, data)
        written.append(path)
    return written, n, nl


def remove(context, name):
    folder = os.path.join(_mod_folder(context), *OUT)
    gone = []
    for ext in (".cchk_pc", ".gchk_pc", ".cpeg_pc", ".gpeg_pc", ".rfaobject"):
        path = os.path.join(folder, name + ext)
        if os.path.isfile(path):
            os.remove(path)
            gone.append(path)
    return gone


# ---------------------------------------------------------------- the panel and its buttons

_MATERIAL_ITEMS = [(m, m.replace("-", " "), f"The game's {m} (rfg_materials.xtbl): strength, sounds and effects")
                   for m in rc.MATERIALS]
_MODE_ITEMS = [("AUTO", "Find it", "The model's own parts if it has two or more, else cuts"),
               ("PARTS", "Its own parts", "Each mesh (or a single mesh's loose parts) is a piece"),
               ("CUT", "Cuts", "Cut the whole model into pieces")]


def _safe(text):
    import re
    return re.sub(r"[^A-Za-z0-9_\-]+", "_", text).strip("_")[:40] or "my_object"


class RFA_OT_chunk_make(bpy.types.Operator):
    """Make the selected model a destructible object: a kit of its pieces (the originals are hidden, not changed)"""
    bl_idname = "rfa.chunk_make"
    bl_label = "Make Destructible from Selected"
    bl_options = {"REGISTER", "UNDO"}

    name: bpy.props.StringProperty(name="Name", default="my_object")
    pieces: bpy.props.EnumProperty(name="Pieces", items=_MODE_ITEMS, default="AUTO")
    cuts: bpy.props.IntProperty(name="Cut Into", default=8, min=2, max=MAX_PIECES, description="How many pieces cuts make")
    material: bpy.props.EnumProperty(name="Material", items=_MATERIAL_ITEMS, default="Concrete-Normal")

    @classmethod
    def poll(cls, context):
        return any(kit_root(o) is None and bv.kit_root(o) is None for o in context.selected_objects)

    def invoke(self, context, event):
        top = context.active_object or context.selected_objects[0]
        while top.parent is not None:
            top = top.parent
        self.name = _safe(top.name)
        return context.window_manager.invoke_props_dialog(self, width=340)

    def execute(self, context):
        try:
            root, n, how = make_kit(context, list(context.selected_objects), _safe(self.name), self.pieces, self.cuts, self.material)
        except Exception as ex:
            import traceback
            traceback.print_exc()
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        self.report({"INFO"}, f"{root.name}: {n} pieces ({how}). Check them, then Export Destructible to Game")
        return {"FINISHED"}


class RFA_OT_chunk_cut(bpy.types.Operator):
    """Cut the selected piece in two (with the same kind of cut as Cuts)"""
    bl_idname = "rfa.chunk_cut"
    bl_label = "Cut Piece in Two"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        o = context.active_object
        return o is not None and o.type == "MESH" and kit_root(o) is not None and o is not kit_root(o)

    def execute(self, context):
        o = context.active_object
        root = kit_root(o)
        bm, mats = _world_mesh(context, [o])
        halves = _cut_in_two(bm, random.Random(len(pieces_of(root))))
        bm.free()
        if halves is None:
            self.report({"ERROR"}, "Too small to cut")
            return {"CANCELLED"}
        coll = o.users_collection[0]
        base = o.name
        bpy.data.objects.remove(o)
        for k, h in enumerate(halves):
            _piece_object(coll, f"{base} {'ab'[k]}", h, mats, root)
        self.report({"INFO"}, f"Cut in two: {len(pieces_of(root))} pieces")
        return {"FINISHED"}


class RFA_OT_chunk_export(bpy.types.Operator):
    """Build the selected destructible object's files and put them where the game and the level editor find them"""
    bl_idname = "rfa.chunk_export"
    bl_label = "Export Destructible to Game"

    @classmethod
    def poll(cls, context):
        return kit_root(context.active_object) is not None

    def execute(self, context):
        root = kit_root(context.active_object)
        try:
            written, n, nl = install(context, root, self.report)
        except Exception as ex:
            import traceback
            traceback.print_exc()
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        for p in written:
            print("RFA Animation Tools: wrote", p)
        self.report({"INFO"}, f"{root['rfa_chunk']}: {n} pieces, {nl} links, {len(written)} files written. In the level "
                              f"editor's Add list as {root['rfa_chunk']}")
        return {"FINISHED"}


class RFA_OT_chunk_remove(bpy.types.Operator):
    """Delete the selected destructible object's files from the game folder (they are permanently deleted)"""
    bl_idname = "rfa.chunk_remove"
    bl_label = "Remove Destructible from Game"

    @classmethod
    def poll(cls, context):
        return kit_root(context.active_object) is not None

    def invoke(self, context, event):
        return context.window_manager.invoke_confirm(self, event)

    def execute(self, context):
        name = kit_root(context.active_object)["rfa_chunk"]
        gone = remove(context, name)
        self.report({"INFO"}, f"{name}: {len(gone)} files deleted" if gone else f"{name}: no files to delete")
        return {"FINISHED"}


class RFA_PT_chunks(bpy.types.Panel):
    bl_label = "RFA Destructible Objects"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "RFA Anim"

    def draw(self, context):
        layout = self.layout
        layout.operator(RFA_OT_chunk_make.bl_idname, icon="MOD_EXPLODE")
        root = kit_root(context.active_object)
        if root is None:
            layout.label(text="Select a model, or a destructible kit", icon="INFO")
            return
        box = layout.box()
        box.label(text=f"{root['rfa_chunk']}: {len(pieces_of(root))} pieces", icon="MOD_EXPLODE")
        box.prop(root, '["rfa_chunk_material"]', text="Material")
        box.prop(root, "rfa_chunk_behaviour")
        box.prop(root, "rfa_chunk_strength")
        box.operator(RFA_OT_chunk_cut.bl_idname, icon="MOD_BOOLEAN")
        from . import blender_game_textures as bgt
        bgt.draw_textures(layout, context)
        box = layout.box()
        box.operator(RFA_OT_chunk_export.bl_idname, icon="EXPORT")
        box.operator(RFA_OT_chunk_remove.bl_idname, icon="TRASH")


classes = (RFA_OT_chunk_make, RFA_OT_chunk_cut, RFA_OT_chunk_export, RFA_OT_chunk_remove, RFA_PT_chunks)


def register():
    for c in classes:
        bpy.utils.register_class(c)
    bpy.types.Object.rfa_chunk_behaviour = bpy.props.EnumProperty(
        name="Behaves Like", items=BEHAVIOURS, default="AUTO",
        description="What the pieces behave as in the game (level_objects.xtbl): hit points, how hard they are to knock "
                    "loose, whether bullets do it")
    bpy.types.Object.rfa_chunk_strength = bpy.props.FloatProperty(
        name="Strength", default=1.0, min=0.1, max=100.0, soft_max=20.0,
        description="How strongly the pieces hold together: the contact areas between them (which the game turns into "
                    "how much their links bear) are multiplied by this. Large, heavy pieces need more than the game's "
                    "own small ones: try 3 to 10 for a big structure that collapses at the first hit")


def unregister():
    for prop in ("rfa_chunk_strength", "rfa_chunk_behaviour"):
        if hasattr(bpy.types.Object, prop):
            delattr(bpy.types.Object, prop)
    for c in reversed(classes):
        bpy.utils.unregister_class(c)
