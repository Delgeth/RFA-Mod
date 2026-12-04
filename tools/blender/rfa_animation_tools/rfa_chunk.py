"""Red Faction: Armageddon destructible objects (.cchk_pc + .gchk_pc, version 62) made from scratch, in plain
Python (no Blender). One breakable object a file: a whole model that breaks into pieces.

The layout is rfa_chunk_layout's (checked by taking all 154 of mp_precache.vpp_pc's chunks apart and laying
them out again byte for byte). What is made here, in the order the file has it:

  header (0x200)   a donor chunk's, with the offsets, sizes, checksums and counts set
  mesh block       version 9 (rfa_vehicle.build_mesh, stride 24, one UV set as the game's chunks): submesh 0
                   the whole object, submesh k+1 piece k; vertices in the object's (its one group's) space
  names, materials the donor's (or given): texture names, material map, materials
  destruction      (on 128) one breakable object:
                     header 44: run-time words, pieces at +12, links at +20, groups (1) at +28, the
                       transform buffer's size at +36
                     pieces (on 128), 64 bytes: box (min, max), position, centre of mass, mass (its volume:
                       the game multiplies by the material's density), group key (group | slot << 16), a
                       run-time word, 0xFF, piece kind 0xFF (3 is the cage panels'), link count (u16)
                     12 bytes a piece: a run-time word, its collision shape (u16), its submesh (u16), its
                       material (the crc of its rfg_materials.xtbl name)
                     each piece's link numbers (u16), then (on 4) the links, 16 bytes: 0, the contact area,
                       the two pieces (i16), flags 0x00100001
                     (on 4) the group, 60 bytes: a name hash, position, rotation (9 floats), the whole
                       submesh (u16), its first piece (u16), how many (u8)
                     (on 4) a box tree: one leaf with every piece (count, box in 1/16 m, a run-time word,
                       the piece numbers)
                     (on 4) run-time data: 20 bytes (0, links at, groups at, size, 0) and its buffer: 40 bytes
                       a piece (0, where its link list is, 0, 12 x 0xFF, 0, 6 x 0xFF, 0, its link count, 0),
                       the link lists, 4 bytes a link, 12 bytes the group (0, 0, 0, 0, its piece count)
                     (on 16) the transform buffer: its size (96 a piece) and zeros
  collision        (on 64) rfa_vehicle.write_collision: an hkpListShape of one convex shape a piece
  object ids       (on 64) one 808-byte record (the donor's, its snap points dropped)
  trees            (on 64) a mark of 0 (no tree: as the game's objects of up to 4 pieces have; objects of 5
                   or more carry one in the game's files, not yet written here), then to 64
"""

import math
import struct
import zlib

try:
    from . import rfa_chunk_layout as L
    from . import rfa_formats as rf
    from . import rfa_vehicle as rv
except ImportError:  # run on its own
    import rfa_chunk_layout as L
    import rfa_formats as rf
    import rfa_vehicle as rv

HEADER = 0x200
MATERIALS = ("Concrete-Weak", "Concrete-Normal", "Concrete-Strong", "Steel-Weak", "Steel-Normal", "Steel-StrongLight",
             "Steel-Strong", "Steel-SuperStrong", "Stone-Normal", "Stone-StrongLight", "Glass-Weak", "Plastic-Weak",
             "Plastic-Normal", "Rubber", "Cardboard-Weak", "Cloth", "Composite-Weak", "Composite-Normal",
             "Composite-Strong", "Carbon", "Electronics-Weak", "Ice-Weak", "Ice-Normal", "Indestructo")
LINK_FLAGS = 0x00100001


def _pad(b, a):
    while len(b) % a:
        b.append(0)


class Piece:
    """One piece: its submesh (rfa_vehicle.Submesh, in the object's space), its convex shape (rfa_vehicle.Convex,
    in the object's space), and what the game keeps of it."""

    def __init__(self, submesh, shape):
        self.submesh = submesh
        pts = shape.vertices
        self.lo = tuple(min(p[a] for p in pts) for a in range(3))
        self.hi = tuple(max(p[a] for p in pts) for a in range(3))
        self.volume, self.centre = _volume_and_centre(shape)
        self.position = tuple((self.lo[a] + self.hi[a]) / 2 for a in range(3))
        self.shape = rounded_inside(shape)


def shape_radius(half):
    """The rounding the game gives a piece's convex shape: about a tenth of its thinnest half-size, at most 5 cm
    (the median over the game's 15,947 convex shapes: 0.107 of the thinnest half-size; none over 0.05)."""
    return max(0.0, min(0.05, 0.1 * min(half)))


def rounded_inside(shape):
    """The convex shape the game would store for these corners: rounded by shape_radius and drawn in by as much,
    so its rounded surface is where the corners are (the game's shapes are their piece's box less the radius on
    every side, to the millimetre). Rounded outside the corners instead, as builds up to 1.11 wrote them (5 cm),
    touching pieces overlapped by 10 cm and burst apart the moment they broke loose."""
    from_ = shape.vertices
    lo = [min(p[a] for p in from_) for a in range(3)]
    hi = [max(p[a] for p in from_) for a in range(3)]
    half = [(hi[a] - lo[a]) / 2 for a in range(3)]
    r = shape_radius(half)
    if r <= 0:
        return rv.Convex(list(from_), list(shape.planes), 0.0)
    mid = [(hi[a] + lo[a]) / 2 for a in range(3)]
    k = [(half[a] - r) / half[a] if half[a] > 0 else 1.0 for a in range(3)]
    verts = [tuple(mid[a] + (p[a] - mid[a]) * k[a] for a in range(3)) for p in from_]
    planes = []
    for pl in shape.planes:
        n, dist = pl[:3], pl[3]
        on = next((i for i, p in enumerate(from_) if abs(n[0] * p[0] + n[1] * p[1] + n[2] * p[2] + dist) < 1e-4), None)
        # a scaling by k turns normals by 1/k (the inverse transpose)
        m = [n[a] / k[a] if k[a] else n[a] for a in range(3)]
        ln = math.sqrt(sum(x * x for x in m)) or 1.0
        m = [x / ln for x in m]
        q = verts[on] if on is not None else tuple(mid[a] - m[a] * 0 for a in range(3))
        planes.append((m[0], m[1], m[2], -(m[0] * q[0] + m[1] * q[1] + m[2] * q[2])))
    return rv.Convex(verts, planes, r)


def _volume_and_centre(shape):
    """A convex shape's volume and centroid (tetrahedra from an inside point to each face's fan)."""
    pts = shape.vertices
    inside = tuple(sum(p[a] for p in pts) / len(pts) for a in range(3))
    vol, c = 0.0, [0.0, 0.0, 0.0]
    for n, dist in [(pl[:3], pl[3]) for pl in shape.planes]:
        face = [p for p in pts if abs(n[0] * p[0] + n[1] * p[1] + n[2] * p[2] + dist) < 1e-4]
        if len(face) < 3:
            continue
        # order the face's corners around its middle
        m = tuple(sum(p[a] for p in face) / len(face) for a in range(3))
        ax = _norm(_sub(face[0], m))
        ay = _cross(n, ax)
        face.sort(key=lambda p: math.atan2(_dot(_sub(p, m), ay), _dot(_sub(p, m), ax)))
        for i in range(1, len(face) - 1):
            a, b, cc = face[0], face[i], face[i + 1]
            v = abs(_dot(_sub(a, inside), _cross(_sub(b, inside), _sub(cc, inside)))) / 6.0
            vol += v
            for k in range(3):
                c[k] += v * (inside[k] + a[k] + b[k] + cc[k]) / 4.0
    if vol <= 1e-12:
        return 1e-6, inside
    return vol, tuple(x / vol for x in c)


def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(a):
    n = math.sqrt(_dot(a, a)) or 1.0
    return (a[0] / n, a[1] / n, a[2] / n)


def touching(pieces, gap=0.02):
    """Links between pieces whose boxes share a face (or overlap), within gap: [(a, b, area)], the area of the face
    the two boxes share (at least 0.01 m^2). Boxes meeting only along an edge or at a corner aren't linked."""
    out = []
    for i in range(len(pieces)):
        for j in range(i + 1, len(pieces)):
            a, b = pieces[i], pieces[j]
            over = [min(a.hi[k], b.hi[k]) - max(a.lo[k], b.lo[k]) for k in range(3)]
            if min(over) < -gap:
                continue
            solid = [k for k in range(3) if over[k] > gap]
            if len(solid) < 2:
                continue  # an edge or a corner
            if len(solid) == 3:  # overlapping: the largest face of the overlap
                area = max(over[0] * over[1], over[1] * over[2], over[0] * over[2])
            else:
                area = over[solid[0]] * over[solid[1]]
            out.append((i, j, max(area, 0.01)))
    return out


# Byte +61 of a piece: 0xFF in nearly all of the game's pieces (23,752 of 26,241 in 308 files), 4 only in catwalks,
# 3 only in the wire cage panels (the donor's kind, which builds before 1.10.1 copied: their broken pieces lost
# their collision and broke too easily in the game).
PIECE_KIND = 0xFF
# The transform buffer (its size also in the object's header, +36): between 48 and 96 bytes a piece in the game's
# files (96 in solid furniture and props, 48 in the cage panels and floors); the most is written.
TRANSFORMS = 96


def destruction(pieces, links, material, group_name="default"):
    """The destruction section (to be put at a multiple of 128) for one breakable object."""
    n, nl = len(pieces), len(links)
    mat_hash = rf.name_hash(material)
    per_piece = [[] for _ in pieces]
    for k, (a, b, _) in enumerate(links):
        per_piece[a].append(k)
        per_piece[b].append(k)
    lo = [min(p.lo[a] for p in pieces) for a in range(3)]
    hi = [max(p.hi[a] for p in pieces) for a in range(3)]

    d = bytearray(struct.pack("<2I", 1, 0))
    _pad(d, 16)
    d += struct.pack("<11I", 0, 0, 0, n, 0, nl, 0, 1, 0, TRANSFORMS * n, 0)
    _pad(d, 128)
    for i, p in enumerate(pieces):
        d += struct.pack("<13f", *p.lo, *p.hi, *p.position, *p.centre, p.volume)
        d += struct.pack("<2I2BH", i << 16, 0, 0xFF, PIECE_KIND, len(per_piece[i]))
    for i in range(n):
        d += struct.pack("<I2HI", 0, i, i + 1, mat_hash)
    for lst in per_piece:
        d += struct.pack(f"<{len(lst)}H", *lst)
    _pad(d, 4)
    for a, b, area in links:
        d += struct.pack("<2f2hI", 0.0, area, a, b, LINK_FLAGS)
    _pad(d, 4)
    d += struct.pack("<I3f9f2HB3x", rf.name_hash(group_name), 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, n)
    _pad(d, 4)
    q = lambda v, up: int(math.ceil(v * 16)) if up else int(math.floor(v * 16))
    box = [max(-32768, min(32767, q(lo[a], False))) for a in range(3)] + [max(-32768, min(32767, q(hi[a], True))) for a in range(3)]
    d += struct.pack("<i6hI", n, *box, 0) + struct.pack(f"<{n}i", *range(n))
    _pad(d, 4)
    # run-time data
    buf = bytearray()
    lists_at = 40 * n
    offs, at = [], lists_at
    for lst in per_piece:
        offs.append(at)
        at += 2 * len(lst)
    for i in range(n):
        buf += struct.pack("<3I", 0, offs[i], 0) + b"\xff" * 12 + struct.pack("<I", 0) + b"\xff" * 6
        buf += struct.pack("<2BI", 0, len(per_piece[i]), 0)
    for lst in per_piece:
        buf += struct.pack(f"<{len(lst)}H", *lst)
    links_at = len(buf)
    buf += bytes(4 * nl)
    groups_at = len(buf)
    buf += struct.pack("<2I2BH", 0, 0, 0, 0, n)
    d += struct.pack("<4iI", 0, links_at, groups_at, len(buf), 0) + buf
    _pad(d, 16)
    d += struct.pack("<I", TRANSFORMS * n) + bytes(TRANSFORMS * n - 4)
    _pad(d, 16)
    return bytes(d)


def _object_id(donor_c):
    """The donor's object id record (808 bytes), its snap points dropped."""
    S = L.walk(donor_c)
    rec = bytearray(donor_c[S["ids"]:S["ids"] + L.OBJID])
    struct.pack_into("<I", rec, 0x24, 0)
    rec[0x28:] = bytes(len(rec) - 0x28)
    return bytes(rec)


def build(pieces, material, donor_c, materials=None, links=None):
    """(c-file, g-file) of one breakable object made of these pieces. materials: (texture names blob, material map,
    material table, [material blocks]) as split() gives them; None takes the donor's. links: [(a, b, area)], None
    for every pair of touching pieces."""
    if not pieces:
        raise ValueError("a breakable object needs at least one piece")
    if links is None:
        links = touching(pieces)
    P = L.split(donor_c)
    if materials is not None:
        P["names"], P["matmap"], P["matptrs"], P["mats"] = materials

    # The mesh: the whole object, then each piece.
    whole = rv.Submesh()
    for p in pieces:
        base = len(whole.positions)
        sm = p.submesh
        whole.positions += sm.positions
        whole.normals += sm.normals
        whole.tangents += sm.tangents
        whole.uvs += sm.uvs
        whole.uvs2 += sm.uvs2
        for mat, tris in sm.blocks:
            whole.blocks.append((mat, [tuple(base + i for i in t) for t in tris]))
    # Each piece's submesh and shape are kept around the piece's own position (its submesh's offset, the group's
    # position less the piece's, takes it back), as the game's chunks have them; the whole one in the group's space.
    local = [_moved(p.submesh, p.position) for p in pieces]
    offsets = [(0.0, 0.0, 0.0)] + [tuple(-x for x in p.position) for p in pieces]
    block, g, crc = build_mesh([whole] + local, offsets)

    header = bytearray(donor_c[:HEADER])
    for off in (0x0C, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C, 0x158, 0x180, 0x1BC):
        struct.pack_into("<I", header, off, 0)
    struct.pack_into("<I", header, 0x18C, 1)
    P["header"] = header
    P["mesh"] = block
    P["general"] = b""
    P["dest"] = destruction(pieces, links, material)
    P["coll"] = rv.write_collision([_moved_shape(p.shape, p.position) for p in pieces])
    P["script"] = b""
    P["ids"] = _object_id(donor_c)
    P["tail"] = b""
    c = bytearray(L.join(P))
    # the trees: a mark of 0 (no tree), then to a multiple of 64
    S = L.walk(bytes(c))
    c = c[:L.A(S["ids_end"], 64)]
    c += bytes(4)
    _pad(c, 64)
    dest, coll = struct.unpack_from("<I", c, 0x28)[0], struct.unpack_from("<I", c, 0x1C)[0]
    struct.pack_into("<I", c, 0x0C, crc)
    struct.pack_into("<I", c, 0x14, S["general_end"] - struct.unpack_from("<I", c, 0x10)[0])
    struct.pack_into("<I", c, 0x18, zlib.crc32(c[coll:coll + len(P["coll"])]) & 0xFFFFFFFF)
    struct.pack_into("<I", c, 0x24, zlib.crc32(c[dest:dest + len(P["dest"])]) & 0xFFFFFFFF)
    struct.pack_into("<I", c, 0x2C, len(P["dest"]))
    struct.pack_into("<I", c, 0x1BC, len(g))
    return bytes(c), g


def _moved(sm, by):
    """A copy of a submesh with its vertices less by."""
    out = rv.Submesh()
    out.positions = [(p[0] - by[0], p[1] - by[1], p[2] - by[2]) for p in sm.positions]
    out.normals, out.tangents, out.uvs, out.uvs2, out.blocks = sm.normals, sm.tangents, sm.uvs, sm.uvs2, sm.blocks
    return out


def _moved_shape(shape, by):
    """A convex shape moved by -by (each plane n.p + d = 0 keeps its normal; d grows by n.by)."""
    verts = [(v[0] - by[0], v[1] - by[1], v[2] - by[2]) for v in shape.vertices]
    planes = [(pl[0], pl[1], pl[2], pl[3] + pl[0] * by[0] + pl[1] * by[1] + pl[2] * by[2]) for pl in shape.planes]
    return rv.Convex(verts, planes, shape.radius)


def build_mesh(submeshes, offsets=None, uv_sets=1):
    """rfa_vehicle.build_mesh's block, written as the game's chunks have it: 24-byte vertices, one UV set (or, with
    uv_sets 2, 28-byte ones with the submesh's second UV set after the first, as 81 of the game's objects and two of
    its level pieces have them: the shaders that scroll a second layer read it); each submesh with its offset (3
    floats in its table entry, 0 for none)."""
    vs = 24 if uv_sets == 1 else 28
    verts = bytearray()
    indices, blocks, table = [], [], []
    base = 0
    for sm in submeshes:
        n = len(sm.positions)
        for v in range(n):
            p = sm.positions[v]
            nx, ny, nz = sm.normals[v]
            t = sm.tangents[v] if v < len(sm.tangents) else (1.0, 0.0, 0.0, 255)
            u, w = sm.uvs[v]
            verts += struct.pack("<3f", *p)
            verts += bytes([rv._pack_byte(nx), rv._pack_byte(ny), rv._pack_byte(nz), 0])
            verts += bytes([rv._pack_byte(t[0]), rv._pack_byte(t[1]), rv._pack_byte(t[2]), int(t[3]) & 0xFF])
            verts += struct.pack("<2h", *(max(-32768, min(32767, int(round(x * 1024)))) for x in (u, w)))
            if uv_sets == 2:
                u2, w2 = sm.uvs2[v] if v < len(sm.uvs2) else (u, w)
                verts += struct.pack("<2h", *(max(-32768, min(32767, int(round(x * 1024)))) for x in (u2, w2)))
        lo = [min((p[a] for p in sm.positions), default=0.0) for a in range(3)]
        hi = [max((p[a] for p in sm.positions), default=0.0) for a in range(3)]
        count = 0
        for mat, tris in sm.blocks:
            if not tris:
                continue
            strip = [base + i for i in rv._strip(tris)]
            first = len(indices)
            indices += strip
            used = [base + i for t in tris for i in t]
            blocks.append((mat, first, len(strip), min(used), max(used)))
            count += 1
        table.append((count, lo, hi, offsets[len(table)] if offsets else (0.0, 0.0, 0.0)))
        base += n
    wide = base > 0xFFFF
    crc = zlib.crc32(bytes(verts)) & 0xFFFFFFFF
    g = bytearray(struct.pack("<I", crc) + bytes(12))
    ioff = len(g)
    g += struct.pack(f"<{len(indices)}{'I' if wide else 'H'}", *indices)
    _pad(g, 16)
    voff = len(g)
    g += verts
    g += struct.pack("<I", crc)
    m = bytearray(0x60)
    struct.pack_into("<4I", m, 0, 9, crc, 0, len(g))
    struct.pack_into("<4I", m, 0x10, 1, len(table), 0x60, base)
    m[0x20], m[0x21], m[0x22], m[0x23] = vs, 2, uv_sets, 0
    struct.pack_into("<6f", m, 0x24, 1, 1, 1, 0, 0, 0)
    struct.pack_into("<3I", m, 0x3C, voff, len(indices), ioff)
    m[0x48], m[0x49] = 4 if wide else 2, 0
    struct.pack_into("<H", m, 0x4A, len(blocks))
    for count, lo, hi, off in table:
        m += struct.pack("<I3f6f", count, *off, *lo, *hi) + bytes(8)
    for mat, first, n, vmin, vmax in blocks:
        m += struct.pack("<HH4I", mat, 0, first, n, vmin, vmax)
    m += bytes(8) + struct.pack("<I", crc)
    struct.pack_into("<I", m, 8, len(m))
    return bytes(m), bytes(g), crc


# ---------------------------------------------------------------- materials (as the vehicles': rl_material_data)


def _cstr(b, at):
    end = b.index(b"\0", at)
    return b[at:end].decode("latin-1")


def donor_materials(c):
    """A chunk's materials as rfa_vehicle.VehicleModel.materials has a vehicle's: [{"block", "flags", "textures":
    [[slot hash, texture name], ...]}] (a block's texture entries are 12 bytes from +0x24: name offset in the
    texture names, slot hash, ...; their count a u16 at +16)."""
    P = L.split(c)
    names = P["names"]
    out = []
    for b in P["mats"]:
        n = struct.unpack_from("<H", b, 16)[0]
        tex = []
        for t in range(n):
            e = 0x24 + 12 * t
            tex.append([struct.unpack_from("<I", b, e + 4)[0], _cstr(names, struct.unpack_from("<I", b, e)[0])])
        out.append({"block": bytes(b), "textures": tex, "flags": struct.unpack_from("<I", b, 12)[0]})
    return out


def materials_section(mats):
    """(texture names, material map, material table, [blocks]) for build(), from materials as donor_materials gives
    them: the names each followed by two NULs (to an even length), the blocks' name offsets set to them."""
    names, at_of = bytearray(), {}
    blocks = []
    for m in mats:
        b = bytearray(m["block"])
        for t, (slot, tex) in enumerate(m["textures"]):
            key = tex.lower()
            if key not in at_of:
                at_of[key] = len(names)
                names += tex.encode("latin-1") + b"\0\0"
                _pad(names, 2)
            struct.pack_into("<2I", b, 0x24 + 12 * t, at_of[key], slot)
        blocks.append(bytes(b))
    n = len(blocks)
    return bytes(names), struct.pack("<2I", 0, n) + bytes(4 * n), bytes(4 * n), blocks
