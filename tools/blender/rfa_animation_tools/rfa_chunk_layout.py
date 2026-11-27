"""Red Faction: Armageddon's destructible object files (.cchk_pc, magic 0xB0CEEFA5, version 62): a walk over
every section, checking each ends where the next begins (all 154 chunks of mp_precache.vpp_pc pass). The
groundwork for writing new ones (the chunk builder); no bpy here.

  header (0x200)   +0x10 the mesh block, +0x14 size, +0x18/+0x1C/+0x20 collision crc / offset / size,
                   +0x24/+0x28/+0x2C destruction crc / offset / size, +0x158 general objects, +0x180
                   script points, +0x18C object ids, +0x19C -1 (MOPP handle), +0x1BC the g-file's size
  mesh block       version 9 (as the vehicles'), its size at +8; stride 24, one UV set in the game's chunks
  texture names    from a multiple of 16: u32 size, then the names (each ending in two NULs)
  material map     from a multiple of 16: run-time word, count n, n run-time words; then from a multiple of
                   16, 4n bytes; then each material from a multiple of 16, starting with its own size
  general objects  from a multiple of 64, 100 bytes each, then each one's name (NUL-ended)
  destruction      at +0x28: count, 4 run-time bytes each; per breakable object from a multiple of 16 a
                   44-byte header (pieces +12, links +20, groups +28), from a multiple of 128 the pieces
                   (64 bytes; link count at +62), 12 bytes a piece, the pieces' link numbers (u16), from 4
                   the links (16), from 4 the groups (60), from 4 a box tree (20-byte nodes, depth first),
                   from 4 20 bytes of run-time data plus its buffer (size at +12), from 16 a transform
                   buffer starting with its size, then to 16
  collision        at +0x1C (on 64): "MCKH", version 5, size, shape count, a Havok 2010 packfile
  script points    from 64, 0x74 bytes each; object ids from 64, 808 bytes each (uid, name[24], index,
                   breakable, snap points)
  trees            from 64: per breakable object a mark (-1 it has a tree, 0 none: the game's objects with 4 pieces
                   or fewer have none, 5 or more always one); then each tree: nodes, entries, entry list sizes and
                   3 run-time words (20 bytes, right after the last one), from 16 the nodes (16 bytes each), the
                   entries (16: a box in 1/16 m and a number), the entry list (u16 each); the file then ends on 64
  The destruction section starts on 128 (it is there, with a count of 0, in files with no breakable object).
  split() and join() take a chunk apart and lay it out again by these rules: every one of the 154 comes back
  byte for byte.
"""

import glob
import os
import struct
import sys

A = lambda v, a: (v + a - 1) // a * a
def u32(d, o): return struct.unpack_from('<I', d, o)[0]
def i32(d, o): return struct.unpack_from('<i', d, o)[0]
def u16(d, o): return struct.unpack_from('<H', d, o)[0]
GEN = 100
OBJID = 808

def box_tree_end(d, root):
    end = [root + 20]
    def walk(node):
        if i32(d, node) < 0:
            return
        while i32(d, node) == 0:
            kids = end[0]; end[0] += 40
            walk(kids)
            second = kids + 20
            if i32(d, second) < 0:
                return
            node = second
        end[0] += i32(d, node) * 4
    walk(root)
    return end[0]

def walk(d):
    S = {}
    assert u32(d, 0) == 0xB0CEEFA5 and u32(d, 4) == 62
    mesh = u32(d, 0x10); at = mesh + u32(d, mesh + 8)
    at = A(at, 16); S['names'] = at; at += 4 + u32(d, at)
    at = A(at, 16); S['matmap'] = at; nmat = u32(d, at + 4); at += 8 + 4 * nmat
    at = A(at, 16); S['matptrs'] = at; at += 4 * nmat
    mats = []
    for k in range(nmat):
        at = A(at, 16); mats.append(at); at += u32(d, at)
    S['mats'] = mats
    ngen = u32(d, 0x158)
    at = A(at, 64); S['general'] = at; at += GEN * ngen
    for k in range(ngen):
        e = d.index(b'\0', at); at = e + 1
    S['general_end'] = at
    dest = u32(d, 0x28)
    S['dest'] = dest
    if dest:
        at = A(dest, 128) if False else dest
        count = u32(d, at); at += 4 + 4 * count
        objs = []
        for k in range(count):
            at = A(at, 16); h = at
            np_, nl, nd = i32(d, h + 12), i32(d, h + 20), i32(d, h + 28)
            at = A(h + 44, 128); pieces = at; at += 64 * np_
            at += 12 * np_
            for p in range(np_):
                at += d[pieces + 64 * p + 62] * 2
            at = A(at, 4) + 16 * nl
            at = A(at, 4) + 60 * nd
            at = box_tree_end(d, A(at, 4))
            at = A(at, 4); at += 20 + i32(d, at + 12)
            at = A(at, 16); at += i32(d, at)
            at = A(at, 16)
            objs.append((h, np_, nl, nd))
        S['dest_objs'] = objs
        S['dest_end'] = at
        assert at == dest + u32(d, 0x2C) or A(at, 64) == u32(d, 0x1C), (hex(at), hex(dest + u32(d, 0x2C)), hex(u32(d, 0x1C)))
    coll = u32(d, 0x1C); S['coll'] = coll
    at = coll + u32(d, 0x20)
    assert d[coll:coll + 4] == b'MCKH'
    nsp = u32(d, 0x180)
    at = A(at, 64); S['script'] = at; at += 0x74 * nsp
    nid = u32(d, 0x18C)
    at = A(at, 64); S['ids'] = at; at += OBJID * nid
    S['ids_end'] = at
    return S


def split(d):
    """The chunk as parts (bytes), with nothing kept that the layout rules can work out."""
    S = walk(d)
    P = {}
    P['header'] = bytearray(d[:0x200])
    m = u32(d, 0x10)
    P['mesh'] = d[m:m + u32(d, m + 8)]
    n = S['names']; P['names'] = d[n + 4:n + 4 + u32(d, n)]
    mm = S['matmap']; nmat = u32(d, mm + 4)
    P['matmap'] = d[mm:mm + 8 + 4 * nmat]
    P['matptrs'] = d[S['matptrs']:S['matptrs'] + 4 * nmat]
    P['mats'] = [d[a:a + u32(d, a)] for a in S['mats']]
    P['general'] = d[S['general']:S['general_end']]
    dest = u32(d, 0x28)
    P['dest'] = d[dest:S['dest_end']] if dest else b''
    c = u32(d, 0x1C); P['coll'] = d[c:c + u32(d, 0x20)]
    P['script'] = d[S['script']:S['script'] + 0x74 * u32(d, 0x180)]
    P['ids'] = d[S['ids']:S['ids_end']]
    t = A(S['ids_end'], 64)
    P['tail'] = d[t:]
    return P

def join(P):
    out = bytearray(P['header'])
    def pad(a):
        while len(out) % a: out.append(0)
    struct.pack_into('<I', out, 0x10, len(out))
    out += P['mesh']
    pad(16); struct.pack_into('<I', out, len(out), 0) if False else None
    out += struct.pack('<I', len(P['names'])) + P['names']
    pad(16); out += P['matmap']
    pad(16); out += P['matptrs']
    for m in P['mats']:
        pad(16); out += m
    pad(64); gen_at = len(out); out += P['general']
    if P['dest']:
        # destruction starts where the game's files put it: next multiple of 64 (checked below)
        pad(128); struct.pack_into('<I', out, 0x28, len(out)); out += P['dest']
    pad(64); struct.pack_into('<I', out, 0x1C, len(out)); struct.pack_into('<I', out, 0x20, len(P['coll'])); out += P['coll']
    pad(64); out += P['script']
    pad(64); out += P['ids']
    pad(64); out += P['tail']
    return bytes(out)


def trees_end(d, S):
    """Where the per-object trees end (the file then ends on the next multiple of 64)."""
    objs = S.get('dest_objs', [])
    at = A(S['ids_end'], 64)
    marks = [i32(d, at + 4 * k) for k in range(len(objs))]
    at += 4 * len(objs)
    for k in range(len(objs)):
        if marks[k] == 0:
            continue
        nn, nlv = i32(d, at), i32(d, at + 8)
        at = A(at + 20, 16) + 16 * nn + 18 * nlv
    return at


if __name__ == '__main__':  # python rfa_chunk_layout.py <folder of .cchk_pc files>
    same = differ = 0
    for p in sorted(glob.glob(os.path.join(sys.argv[1] if len(sys.argv) > 1 else '.', '*.cchk_pc'))):
        d = open(p, 'rb').read()
        S = walk(d)
        ok = A(trees_end(d, S), 64) == len(d) and join(split(d)) == d
        same += ok
        differ += not ok
        if not ok:
            print('differs:', os.path.basename(p))
    print('come back byte for byte:', same, ' differ:', differ)
