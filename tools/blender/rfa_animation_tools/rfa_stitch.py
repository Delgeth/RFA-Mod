"""Red Faction: Armageddon level geometry pieces ("stitch pieces": .cstch_pc + .gstch_pc) made from scratch, in plain
Python (no Blender). A stitch piece is the same file as a destructible object (version 62, rfa_chunk_layout) holding
one general object (not breakable) and a triangle-mesh collision under a Havok MOPP tree; levels place them through
their stitch lists (the RFA-Mod level editor adds them as level geometry).

What is made, as the game's 65 stitch pieces in mp_precache.vpp_pc have it:
  header (0x200)   a donor piece's, with the offsets, sizes, checksums and counts set
  mesh block       version 9, stride 24, one UV set: one submesh (the game's often have a second, a far-away
                   copy: general object flags 0x240; without one 0x200)
  names, materials the donor's (or given)
  general object   (on 64) 100 bytes: a run-time word, box (min, max), position (0), rotation (identity), two
                   collision models (0xFFFF: the file's own collision is used), flags 0x200, its submesh (0),
                   the far-away submesh (-1); then its name
  destruction      (on 128) a count of 0
  collision        (on 64) "MCKH" 5, a Havok 2010 packfile: an hkpListShape of one child, an hkpMoppBvTreeShape,
                   its hkpMoppCode, and the game's havok_mesh_shape (vertices, 16-bit triangles); the tree's leaves
                   are the triangles. Ported from the level editor's RfaFormats (PieceCollision.Section,
                   StitchList.TreeFrame / TreeCode, Havok2010Packfile), which wrote the terrain pieces the game
                   was seen standing on.
  object ids       (on 64) the donor's record (uid, "default", index -1: the file as a whole)
"""

import math
import struct
import zlib

try:
    from . import rfa_chunk as rc
    from . import rfa_chunk_layout as L
except ImportError:  # run on its own
    import rfa_chunk as rc
    import rfa_chunk_layout as L

HEADER = 0x200
RADIUS = 0.01  # the mesh shape's radius: its surface lies this far round its triangles
# General object flags: 0x200 on all of the game's pieces; 0x40 with a second submesh (+0x5A), which 201 of the 209
# pieces in the precaches have: a simpler copy of the piece (about 70% of its triangles). The 8 without are roads,
# tunnels, flat ice and a distant vista: pieces nothing needs to be shadowed by. Ours without one let light through
# (2026-12-02), so they get one: the piece's own mesh again.
FLAGS = 0x200
SECOND_MESH = 0x40


# ---------------------------------------------------------------- the Havok packfile


CLASSES = ((0x75585EF6, "hkClass"), (0x5C7EA4C2, "hkClassMember"), (0x8A3609CF, "hkClassEnum"),
           (0xCE6F8A6C, "hkClassEnumItem"), (0xA1937CBD, "hkpListShape"), (0x90B29D39, "hkpMoppBvTreeShape"),
           (0x924C2661, "hkpMoppCode"), (0xB22A5053, "havok_mesh_shape"))
MAGIC0, MAGIC1 = 0x57E0E057, 0x10C0C010
NAMES_AT = 0xD0


def _pad16(b, fill):
    while len(b) % 16:
        b.append(fill)


def packfile(classes, contents, data, locals_, globals_, objects):
    """A Havok hk_2010.2.0-r1 packfile (as the level editor's Havok2010Packfile.Write)."""
    names = bytearray()
    name_at = {}
    for sig, name in classes:
        names += struct.pack("<I", sig) + b"\x09"
        name_at[name] = len(names)
        names += name.encode("ascii") + b"\0"
    _pad16(names, 0xFF)
    d = bytearray(data)
    _pad16(d, 0)
    data_len = len(d)
    for f, t in locals_:
        d += struct.pack("<2i", f, t)
    _pad16(d, 0xFF)
    global_at = len(d)
    for f, t in globals_:
        d += struct.pack("<3i", f, 2, t)
    _pad16(d, 0xFF)
    virtual_at = len(d)
    for at, name in objects:
        d += struct.pack("<3i", at, 0, name_at[name])
    _pad16(d, 0xFF)
    end = len(d)
    data_at = NAMES_AT + len(names)
    p = bytearray(struct.pack("<4I", MAGIC0, MAGIC1, 0, 8))
    p += bytes([4, 1, 0, 1])
    p += struct.pack("<3i", 3, 2, 0)
    p += struct.pack("<2i", 0, name_at[contents])
    v = bytearray(16)
    v[:14] = b"hk_2010.2.0-r1"
    v[15] = 0xFF
    p += v
    p += struct.pack("<2i", 0, -1)

    def section(name, start, local_at, global_off, virtual_off, end_off):
        n = bytearray(20)
        n[:len(name)] = name.encode("ascii")
        n[19] = 0xFF
        return bytes(n) + struct.pack("<7i", start, local_at, global_off, virtual_off, end_off, end_off, end_off)
    p += section("__classnames__", NAMES_AT, len(names), len(names), len(names), len(names))
    p += section("__types__", data_at, 0, 0, 0, 0)
    p += section("__data__", data_at, data_len, global_at, virtual_at, end)
    assert len(p) == NAMES_AT
    return bytes(p + names + d)


def mckh(pack, shapes=1):
    return b"MCKH" + struct.pack("<3i", 5, 16 + len(pack), shapes) + pack


# ---------------------------------------------------------------- the MOPP tree


def tree_frame(lo, hi, margin):
    """Where a tree's frame starts and its size (one for all axes), so nothing falls in its last 256th."""
    size = (max(hi[a] - lo[a] for a in range(3)) + 2 * margin) * 256 / 254
    return tuple(lo[a] - margin for a in range(3)), size


def _cell(v, o, size, spare):
    at = (v - o) * 256 / size + spare
    if not (0 <= at < 255):
        raise ValueError(f"a box reaches past the tree's frame ({at:.1f} of its 256ths)")
    return int(math.floor(at))


def _tree_code(boxes, frm, size, leaf_boxes):
    lo = [[_cell(b[0][a], frm[a], size, -0.001) for a in range(3)] for b in boxes]
    hi = [[_cell(b[1][a], frm[a], size, 0.001) + 1 for a in range(3)] for b in boxes]
    code = bytearray()
    too_long = [False]

    def leaf(n):
        if leaf_boxes:
            code.extend((0x28, lo[n][2], hi[n][2], 0x27, lo[n][1], hi[n][1], 0x26, lo[n][0], hi[n][0]))
        if n < 32:
            code.append(0x30 + n)
        elif n < 256:
            code.extend((0x50, n))
        else:
            code.extend((0x51, n >> 8, n & 0xFF))

    # Iterative (a deep tree of thousands of triangles would pass Python's recursion limit): each job either
    # writes a node or patches the jump of a split once its low side is written.
    jobs = [("node", list(range(len(boxes))))]
    while jobs:
        kind, arg = jobs.pop()
        if kind == "patch":
            at, low_start = arg
            jump = len(code) - low_start
            if jump > 0xFFFF:
                too_long[0] = True
            code[at + 5], code[at + 6] = (jump >> 8) & 0xFF, jump & 0xFF
            continue
        pieces = arg
        if len(pieces) == 1:
            leaf(pieces[0])
            continue
        axis = max(range(3), key=lambda a: max(lo[n][a] + hi[n][a] for n in pieces) - min(lo[n][a] + hi[n][a] for n in pieces))
        srt = sorted(pieces, key=lambda n: lo[n][axis] + hi[n][axis])
        low, high = srt[:len(srt) // 2], srt[len(srt) // 2:]
        at = len(code)
        code.extend((0x23 + axis, max(hi[n][axis] for n in low), min(lo[n][axis] for n in high), 0, 0, 0, 0))
        # low side next, then the patch, then the high side
        jobs.append(("node", high))
        jobs.append(("patch", (at, len(code))))
        jobs.append(("node", low))
    return None if too_long[0] else bytes(code)


def tree_code(boxes, frm, size):
    if not 0 < len(boxes) <= 65536:
        raise ValueError(f"{len(boxes)} leaves: a tree holds 1 to 65,536")
    code = _tree_code(boxes, frm, size, True) or _tree_code(boxes, frm, size, False)
    if code is None:
        raise ValueError("the collision tree is too long for 16-bit jumps (too many triangles)")
    return code


# ---------------------------------------------------------------- the collision section


def collision(vertices, triangles, tree=None, surface=0):
    """The collision section for a triangle mesh (vertices: (x, y, z) in the game's axes; triangles: index
    triples), as the level editor's PieceCollision.Section. tree: (from, scale, code) to use instead of one
    built here (for checking against the game's own)."""
    if not 0 < len(vertices) <= 65536 or not triangles:
        raise ValueError("a collision mesh needs 1 to 65,536 vertices and some triangles")
    lo = [min(v[a] for v in vertices) for a in range(3)]
    hi = [max(v[a] for v in vertices) for a in range(3)]
    if tree is None:
        frm, size = tree_frame(lo, hi, 0.05)
        boxes = []
        for t in triangles:
            a, b, c = (vertices[i] for i in t)
            boxes.append(([min(a[k], b[k], c[k]) - RADIUS for k in range(3)], [max(a[k], b[k], c[k]) + RADIUS for k in range(3)]))
        code = tree_code(boxes, frm, size)
        scale = 16777216.0 / size
    else:
        frm, scale, code = tree
    nt, nv = len(triangles), len(vertices)
    half = [(hi[a] - lo[a]) / 2 + RADIUS for a in range(3)]
    mid = [(hi[a] + lo[a]) / 2 for a in range(3)]

    d = bytearray()
    lst, tree, cod, cod_bytes = 0, 0x80, 0xC0, 0xF0
    d += bytes(0x80)
    struct.pack_into("<iI", d, lst + 0x1C, 1, 0x80000001)
    # The tree shape's user word: the surface's effect material (rfg_effect_materials.xtbl, by surface_hash), what
    # footsteps, impacts and tyres sound and look like on it; 0 the default (504 of ruin01's 517 pieces). The game's
    # collision model keeps it at +8, and a stitch list saves it per piece at +0x54 (the editor reads it back).
    struct.pack_into("<4f", d, lst + 0x30, *half, 0.0)
    struct.pack_into("<4f", d, lst + 0x40, *mid, 1.0)
    d[lst + 0x50:lst + 0x70] = b"\xff" * 0x20
    d += bytes(0x40)
    struct.pack_into("<I", d, tree + 0x08, surface)
    d += bytes(0x30)
    struct.pack_into("<4f", d, cod + 0x10, *frm, scale)
    struct.pack_into("<iIi", d, cod + 0x24, len(code), 0x80000000 | len(code), 1)
    d += code
    _pad16(d, 0)
    shape = len(d)
    part = shape + 0x110
    d += bytes(0x110 + 0x70)
    struct.pack_into("<i", d, shape + 0x14, 0x100)
    for at in (shape + 0x20, part):
        struct.pack_into("<i", d, at + 0x00, 0x100)
        struct.pack_into("<i", d, at + 0x08, 0x10000)
        struct.pack_into("<i", d, at + 0x14, nt)
        struct.pack_into("<i", d, at + 0x1C, nv)
        struct.pack_into("<i", d, at + 0x24, 12)
        struct.pack_into("<i", d, at + 0x2C, 0x20006)
        for k in range(0x5C, 0x70, 4):
            struct.pack_into("<f", d, at + k, 1.0)
    struct.pack_into("<4f", d, shape + 0x90, *half, RADIUS)
    struct.pack_into("<4f", d, shape + 0xA0, *mid, 0.0)
    struct.pack_into("<i", d, shape + 0xB4, 12)
    struct.pack_into("<iI", d, shape + 0xBC, 1, 0x80000001)
    struct.pack_into("<I", d, shape + 0xCC, 0x80000000)
    struct.pack_into("<I", d, shape + 0xD8, 0x80000000)
    struct.pack_into("<i", d, shape + 0xDC, 6)
    struct.pack_into("<if", d, shape + 0xE4, nt, RADIUS)
    struct.pack_into("<iI", d, shape + 0xF4, nv, 0x80000000 | nv)
    struct.pack_into("<iI", d, shape + 0x100, nt, 0x80000000 | nt)
    vert_at = len(d)
    for v in vertices:
        d += struct.pack("<3f", *v)
    _pad16(d, 0)
    tri_at = len(d)
    for t in triangles:
        d += struct.pack("<3H", *t)
    pack = packfile(CLASSES, "hkpListShape", d,
                    [(lst + 0x18, lst + 0x70), (cod + 0x20, cod_bytes), (shape + 0xB8, part), (shape + 0xF0, vert_at), (shape + 0xFC, tri_at)],
                    [(lst + 0x70, tree), (tree + 0x14, cod), (tree + 0x34, shape)],
                    [(lst, "hkpListShape"), (tree, "hkpMoppBvTreeShape"), (cod, "hkpMoppCode"), (shape, "havok_mesh_shape")])
    return mckh(pack, 1)


# rfg_effect_materials.xtbl's materials: what walking, driving and shooting on a surface sounds and looks like.
SURFACES = ("Terrain", "Dirt", "Sand", "Gravel", "Snow", "Stone", "Concrete", "Steel", "Wood", "Glass", "Ice", "Plastic",
            "Rubber", "Cloth", "Composite", "Carbon", "Electronics", "Cardboard", "Porocite", "Unobtanium", "Magma", "Water",
            "Bio", "Crystal", "Crystal Infected", "Alien Pod", "Alien Flesh", "Alien Vines", "Alien Weak Spot",
            "Monolith Flesh", "Monolith Bone", "Forcefield Mar", "Forcefield Nano", "Flesh", "Invisible_Barrier")


def surface_hash(name):
    """The word a stitch piece's collision names its surface by (Steel: 0x48BD168E, as ruin01's bridge has it); 0 for
    the default."""
    return rc.rf.name_hash(name) if name and name != "DEFAULT" else 0


def weld(positions, triangles, places=4):
    """(vertices, triangles) with vertices at the same place merged (the render mesh splits them by normal and UV)
    and triangles with two corners at one place left out."""
    index, verts, tris = {}, [], []
    remap = []
    for p in positions:
        k = tuple(round(x, places) for x in p)
        i = index.get(k)
        if i is None:
            i = index[k] = len(verts)
            verts.append(tuple(p))
        remap.append(i)
    for t in triangles:
        a, b, c = (remap[i] for i in t)
        if a != b and b != c and a != c:
            tris.append((a, b, c))
    return verts, tris


# ---------------------------------------------------------------- the piece


def general_object(lo, hi, name):
    rec = bytearray(100)
    struct.pack_into("<6f", rec, 4, *lo, *hi)
    struct.pack_into("<9f", rec, 40, 1, 0, 0, 0, 1, 0, 0, 0, 1)
    struct.pack_into("<HHHhh", rec, 76, 0xFFFF, 0xFFFF, FLAGS | SECOND_MESH, 0, 1)
    return bytes(rec) + name.encode("latin-1") + b"\0"


def build(submesh, coll_vertices, coll_triangles, donor_c, name, materials=None, surface=0, uv_sets=1):
    """(c-file, g-file) of a stitch piece: the submesh drawn (rfa_vehicle.Submesh, the game's axes, around the
    piece's origin) and the collision triangles (the same space). materials as rfa_chunk.build's."""
    if not submesh.positions:
        raise ValueError("the piece has no triangles")
    P = L.split(donor_c)
    if materials is not None:
        P["names"], P["matmap"], P["matptrs"], P["mats"] = materials
    block, g, crc = rc.build_mesh([submesh, submesh], uv_sets=uv_sets)
    lo = [min(p[a] for p in submesh.positions) for a in range(3)]
    hi = [max(p[a] for p in submesh.positions) for a in range(3)]
    header = bytearray(donor_c[:HEADER])
    for off in (0x0C, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C, 0x180, 0x1BC):
        struct.pack_into("<I", header, off, 0)
    struct.pack_into("<I", header, 0x158, 1)
    struct.pack_into("<I", header, 0x18C, 1)
    P["header"] = header
    P["mesh"] = block
    P["general"] = general_object(lo, hi, name)
    P["dest"] = struct.pack("<I", 0)
    P["coll"] = collision(coll_vertices, coll_triangles, surface=surface)
    P["script"] = b""
    S0 = L.walk(donor_c)
    P["ids"] = donor_c[S0["ids"]:S0["ids"] + L.OBJID]
    P["tail"] = b""
    c = bytearray(L.join(P))
    _pad = rc._pad
    _pad(c, 64)
    S = L.walk(bytes(c))
    dest, coll = struct.unpack_from("<I", c, 0x28)[0], struct.unpack_from("<I", c, 0x1C)[0]
    struct.pack_into("<I", c, 0x0C, crc)
    struct.pack_into("<I", c, 0x14, S["general_end"] - struct.unpack_from("<I", c, 0x10)[0])
    struct.pack_into("<I", c, 0x18, zlib.crc32(c[coll:coll + len(P["coll"])]) & 0xFFFFFFFF)
    struct.pack_into("<I", c, 0x24, zlib.crc32(c[dest:dest + len(P["dest"])]) & 0xFFFFFFFF)
    struct.pack_into("<I", c, 0x2C, len(P["dest"]))
    struct.pack_into("<I", c, 0x1BC, len(g))
    return bytes(c), g
