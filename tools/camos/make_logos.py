r"""RFA-Mod: the team logos (Team Anarchy, Damage Control, Capture the Flag: Red Faction's and the blue team's).

    python make_logos.py <RFA>\build\pc\cache <RFG>\build\pc\cache <RFA>\camos

Takes the logos from Red Faction: Guerrilla's own interface (your copy of it, read only): the multiplayer
scoreboard's team logos (ui_fsmap_guerrilla_logo, ui_fsmap_edf_logo) and the multiplayer HUD's white ones
(ui_hud_guerilla_logo_white, ui_hud_edf_logo_white), each a picture on one of Guerrilla's bitmap sheets
(misc.vpp_pc's bitmap_sheets.xtbl: the sheet's name, the picture's place on it), the sheet a texture of one of its
interface or misc pegs. Writes <out>\logos.cpeg_pc / .gpeg_pc (32-bit, one mip level, as the reticles):
  rfac_logo_rf.tga, rfac_logo_edf.tga             the coloured logos (the lobby's and the results' team rows)
  rfac_logo_rf_white.tga, rfac_logo_edf_white.tga the white ones (tinted on the HUD)
Nothing of Guerrilla's is kept in RFA-Mod itself: run this on a machine with both games.
"""
import sys, os, re, struct
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_camos as m
import make_reticles as r

WANTED = [('rfac_logo_rf.tga', 'ui_fsmap_guerrilla_logo'), ('rfac_logo_edf.tga', 'ui_fsmap_edf_logo'),
          ('rfac_logo_rf_white.tga', 'ui_hud_guerilla_logo_white'), ('rfac_logo_edf_white.tga', 'ui_hud_edf_logo_white')]


def sheets(xtbl):
    """picture -> (sheet, x, y, w, h)"""
    out = {}
    for block in xtbl.split('<BitmapSheets>')[1:]:  # (each sheet's own part: its closing tag isn't always there)
        sheet = re.search(r'<Name>(.*?)</Name>', block).group(1).strip()
        for p in re.findall(r'<Properties>(.*?)</Properties>', block, re.S):
            f = {k: re.search('<%s>(.*?)</%s>' % (k, k), p) for k in ('Name', 'StartX', 'StartY', 'ImageWidth', 'ImageHeight')}
            if all(f.values()):
                out[f['Name'].group(1).strip().lower()] = (sheet, int(f['StartX'].group(1)), int(f['StartY'].group(1)),
                                                          int(f['ImageWidth'].group(1)), int(f['ImageHeight'].group(1)))
    return out


def dxt_alpha(buf, w, h, kind):
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    a = np.frombuffer(buf, np.uint8, count=bw * bh * 16).reshape(bw * bh, 16)
    if kind == 3:  # DXT3: 4 bits each
        nib = np.stack([(a[:, i // 2] >> (4 * (i % 2))) & 15 for i in range(16)], 1).astype(np.float32) * 17
    else:  # DXT5: two ends and 3-bit indices
        a0 = a[:, 0].astype(np.float32); a1 = a[:, 1].astype(np.float32)
        bits = np.zeros(len(a), np.uint64)
        for i in range(6): bits |= a[:, 2 + i].astype(np.uint64) << np.uint64(8 * i)
        idx = np.stack([(bits >> np.uint64(3 * i)) & np.uint64(7) for i in range(16)], 1).astype(np.int64)
        pal8 = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)], 1)
        pal6 = np.stack([a0, a1] + [((5 - k) * a0 + k * a1) / 5 for k in range(1, 5)] + [np.zeros_like(a0), np.full_like(a0, 255)], 1)
        pal = np.where((a0 > a1)[:, None], pal8, pal6)
        nib = np.take_along_axis(pal, idx, 1)
    return nib.reshape(bh, bw, 4, 4).transpose(0, 2, 1, 3).reshape(bh * 4, bw * 4)[:h, :w]


def colour_dxt(buf, w, h, block):
    """The colour half of DXT3/5 blocks (each 16 bytes, colour in the last 8)."""
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    a = np.frombuffer(buf, np.uint8, count=bw * bh * block).reshape(bw * bh, block)[:, block - 8:]
    return m.decode_dxt1(a.tobytes(), w, h)


def decode(gpu, t):
    w, h, fmt, off = t['w'], t['h'], t['fmt'], t['off']
    if fmt == 407:
        px = np.frombuffer(gpu, np.uint8, count=w * h * 4, offset=off).reshape(h, w, 4)
        return px[:, :, [2, 1, 0, 3]].astype(np.float32)
    if fmt == 400:
        rgb = m.decode_dxt1(gpu[off:], w, h)
        return np.dstack([rgb, np.full((h, w), 255, np.float32)])
    if fmt in (401, 402):
        size = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
        buf = gpu[off:off + size]
        return np.dstack([colour_dxt(buf, w, h, 16), dxt_alpha(buf, w, h, 3 if fmt == 401 else 5)])
    raise ValueError('texture format %d' % fmt)


def find_sheet(packs, sheet):
    """The sheet's texture (<sheet>.tga) in any peg of Guerrilla's interface / misc (also inside str2 containers)."""
    want = (sheet + '.tga').lower()
    for pack in packs:
        for e in pack['ents']:
            name = e[0].lower()
            if name.endswith('.cpeg_pc') or name.endswith('.cvbm_pc'):
                found = look(pack, e, want, pack)
                if found: return found
        for e in pack['ents']:
            if e[0].lower().endswith('.str2_pc'):
                try:
                    q = m.read_pack(bytes(pack['get'](e)))
                except Exception:
                    continue
                for f in q['ents']:
                    if f[0].lower().endswith('.cpeg_pc') or f[0].lower().endswith('.cvbm_pc'):
                        found = look(q, f, want, q)
                        if found: return found
    return None


def look(pack, e, want, owner):
    cpu = bytes(pack['get'](e))
    try:
        ts = m.peg_entries(cpu)
    except Exception:
        return None
    for t in ts:
        if t['name'].lower() == want:
            gname = e[0][:-8] + ('.gpeg_pc' if e[0].lower().endswith('.cpeg_pc') else '.gvbm_pc')
            ge = {x[0].lower(): x for x in owner['ents']}.get(gname.lower())
            if not ge: return None
            return t, bytes(owner['get'](ge))
    return None


def main(rfa_cache, rfg_cache, out):
    misc = m.read_pack(open(os.path.join(rfg_cache, 'misc.vpp_pc'), 'rb').read())
    me = {x[0].lower(): x for x in misc['ents']}
    places = sheets(bytes(misc['get'](me['bitmap_sheets.xtbl'])).decode('latin1'))
    iface = m.read_pack(open(os.path.join(rfg_cache, 'interface.vpp_pc'), 'rb').read())
    cache = {}
    pictures = []
    for file, picture in WANTED:
        place = places.get(picture.lower())
        if not place:
            print('no', picture, 'on any sheet'); continue
        sheet, x, y, w, h = place
        if sheet not in cache: cache[sheet] = find_sheet([misc, iface], sheet)
        got = cache[sheet]
        if not got:
            print('no texture for the sheet', sheet); continue
        t, gpu = got
        img = decode(gpu, t)[y:y + h, x:x + w]
        pictures.append((file, np.clip(np.round(img), 0, 255).astype(np.uint8)))
        print(file, '<-', picture, 'on', sheet, '(%dx%d, format %d)' % (w, h, t['fmt']))
    if not pictures:
        raise SystemExit('no logos found')
    template = r.template_entry(rfa_cache)
    gpu = bytearray(); entries = bytearray(); text = bytearray()
    for name, rgba in pictures:
        hh, ww = rgba.shape[:2]
        data = rgba[:, :, [2, 1, 0, 3]].tobytes()
        while len(gpu) % 16: gpu += b'\0'
        e = bytearray(template); struct.pack_into('<IHH', e, 0, len(gpu), ww, hh); struct.pack_into('<I', e, 0x14, 0)
        e[27] = 1; struct.pack_into('<I', e, 28, len(data))
        entries += e; gpu += data; text += name.encode() + b'\0'
    n = len(pictures); cpu = bytearray(0x18) + entries + text
    cpu[0:4] = b'GEKV'; struct.pack_into('<HH', cpu, 4, 10, 0)
    struct.pack_into('<II', cpu, 8, len(cpu), len(gpu)); struct.pack_into('<HHHH', cpu, 0x10, n, 0, n, 16)
    open(os.path.join(out, 'logos.cpeg_pc'), 'wb').write(cpu)
    open(os.path.join(out, 'logos.gpeg_pc'), 'wb').write(gpu)
    print(n, 'logos written to', out)


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3])
