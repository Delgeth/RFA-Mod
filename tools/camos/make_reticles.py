r"""RFA-Mod: the custom reticles' pictures (Options > Gameplay's RETICLE; the HUD's ui_hud.lua override).

    python make_reticles.py <game>\build\pc\cache <game>\camos

Writes <out>\reticles.cpeg_pc / .gpeg_pc: each picture white on clear (32-bit, one mip level, the format of the game's
own lobby pictures), so the HUD tints it any colour, with a soft dark edge so it shows on bright ground:
  centre pictures, 64 x 64 (the HUD shows them at half size): rfac_ret_dot / _plus / _chevron / _diamond.tga
  rings, 128 x 128 (the HUD sizes them with the weapon's spread): rfac_ret_ring / _brackets.tga
  previews for CUSTOMIZATION's RETICLES screen, 256 x 128: rfac_retprev_<style>.tga (each style as the HUD draws it,
  at twice the size) and rfac_retprev_bg.tga (the scene behind them, in colour: not tinted)
  locked looks, 128 x 128, for the XP card's and stats card's next unlock: rfac_retlock_<style>.tga (the styles that
  unlock with the Anarchy level, over the scene with a padlock, as the level camos' locked swatches)
(The entry each is made from: one of the game's own 32-bit interface pictures, ui_mp_lobby_map_random's.)
"""
import sys, os, struct, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_camos as m

SS = 4  # (drawn at 4 times the size, then shrunk: smooth edges)


def canvas(size):
    return Image.new('L', (size * SS, size * SS), 0)


def finish(mask):
    """A mask drawn at SS times the size -> RGBA, white where drawn, a soft dark edge round it."""
    size = mask.size[0] // SS
    white = mask.resize((size, size), Image.LANCZOS)
    edge = mask.filter(ImageFilter.MaxFilter(SS * 2 + 1)).resize((size, size), Image.LANCZOS).filter(ImageFilter.GaussianBlur(0.6))
    w = np.asarray(white, np.float32) / 255
    e = np.asarray(edge, np.float32) / 255 * 0.55
    alpha = w + e * (1 - w)
    rgb = np.where(alpha[..., None] > 0, (w / np.maximum(alpha, 1e-6))[..., None] * 255, 0)
    out = np.dstack([np.repeat(rgb, 3, axis=2), alpha[..., None] * 255])
    return np.clip(out, 0, 255).astype(np.uint8)


def dot():
    c = canvas(64); d = ImageDraw.Draw(c); k = SS
    d.ellipse([(32 - 3.5) * k, (32 - 3.5) * k, (32 + 3.5) * k, (32 + 3.5) * k], fill=255)
    return finish(c)


def plus():
    c = canvas(64); d = ImageDraw.Draw(c); k = SS
    t, gap, arm = 2.5, 5, 13
    for x0, y0, x1, y1 in [(-t, -gap - arm, t, -gap), (-t, gap, t, gap + arm), (-gap - arm, -t, -gap, t), (gap, -t, gap + arm, t)]:
        d.rectangle([(32 + x0) * k, (32 + y0) * k, (32 + x1) * k, (32 + y1) * k], fill=255)
    d.ellipse([(32 - 2.5) * k, (32 - 2.5) * k, (32 + 2.5) * k, (32 + 2.5) * k], fill=255)
    return finish(c)


def chevron():
    c = canvas(64); d = ImageDraw.Draw(c); k = SS
    pts = [(32 - 14, 32 + 12), (32, 32 + 1), (32 + 14, 32 + 12)]
    d.line([(x * k, y * k) for x, y in pts], fill=255, width=int(4 * k), joint='curve')
    d.ellipse([(32 - 2.5) * k, (32 - 6.5) * k, (32 + 2.5) * k, (32 - 1.5) * k], fill=255)
    return finish(c)


def diamond():
    c = canvas(64); d = ImageDraw.Draw(c); k = SS
    r = 13
    pts = [(32, 32 - r), (32 + r, 32), (32, 32 + r), (32 - r, 32), (32, 32 - r)]
    d.line([(x * k, y * k) for x, y in pts], fill=255, width=int(3 * k), joint='curve')
    d.ellipse([(32 - 2.5) * k, (32 - 2.5) * k, (32 + 2.5) * k, (32 + 2.5) * k], fill=255)
    return finish(c)


def ring():
    c = canvas(128); d = ImageDraw.Draw(c); k = SS
    r = 58
    d.ellipse([(64 - r) * k, (64 - r) * k, (64 + r) * k, (64 + r) * k], outline=255, width=int(5 * k))
    return finish(c)


def brackets():
    c = canvas(128); d = ImageDraw.Draw(c); k = SS
    t, x, h, lip = 5, 8, 40, 14
    for side in (-1, 1):
        cx = 64 + side * (64 - x)
        d.rectangle([(min(cx, cx - side * t)) * k, (64 - h) * k, (max(cx, cx - side * t)) * k, (64 + h) * k], fill=255)
        for y in (64 - h, 64 + h - t):
            x0, x1 = sorted([cx, cx - side * lip])
            d.rectangle([x0 * k, y * k, x1 * k, (y + t) * k], fill=255)
    return finish(c)


def finish_wide(mask):
    """As finish, for a 256 x 128 preview."""
    w, h = mask.size[0] // SS, mask.size[1] // SS
    white = mask.resize((w, h), Image.LANCZOS)
    edge = mask.filter(ImageFilter.MaxFilter(SS * 2 + 1)).resize((w, h), Image.LANCZOS).filter(ImageFilter.GaussianBlur(0.6))
    wv = np.asarray(white, np.float32) / 255
    e = np.asarray(edge, np.float32) / 255 * 0.55
    alpha = wv + e * (1 - wv)
    rgb = np.where(alpha[..., None] > 0, (wv / np.maximum(alpha, 1e-6))[..., None] * 255, 0)
    out = np.dstack([np.repeat(rgb, 3, axis=2), alpha[..., None] * 255])
    return np.clip(out, 0, 255).astype(np.uint8)


# ---- previews: each style as the HUD draws it, at twice the size (the game's ticks 18 px out, 8 x 15; a ring 46 px
# wide at no spread), 256 x 128, for the RETICLES screen; and the scene behind them (not tinted) ----
class Pen:
    def __init__(self):
        self.img = Image.new('L', (256 * SS, 128 * SS), 0); self.d = ImageDraw.Draw(self.img)
    def rect(self, x0, y0, x1, y1): self.d.rectangle([x0 * SS, y0 * SS, x1 * SS, y1 * SS], fill=255)
    def disc(self, x, y, r): self.d.ellipse([(x - r) * SS, (y - r) * SS, (x + r) * SS, (y + r) * SS], fill=255)
    def ring(self, x, y, r, t): self.d.ellipse([(x - r) * SS, (y - r) * SS, (x + r) * SS, (y + r) * SS], outline=255, width=int(t * SS))
    def lines(self, pts, t): self.d.line([(x * SS, y * SS) for x, y in pts], fill=255, width=int(t * SS), joint='curve')


def ticks(p, x, y, k, top=True):
    out, l, t = 18 * k, 13 * k, 2.6 * k
    if top: p.rect(x - t, y - out - l, x + t, y - out)
    p.rect(x - t, y + out, x + t, y + out + l)
    p.rect(x - out - l, y - t, x - out, y + t)
    p.rect(x + out, y - t, x + out + l, y + t)


def center(p, x, y, k, kind):
    if kind == 'dot': p.disc(x, y, 3.5 * k)
    elif kind == 'plus':
        t, gap, arm = 1.25 * k, 2.5 * k, 6.5 * k
        for x0, y0, x1, y1 in [(-t, -gap - arm, t, -gap), (-t, gap, t, gap + arm), (-gap - arm, -t, -gap, t), (gap, -t, gap + arm, t)]:
            p.rect(x + x0, y + y0, x + x1, y + y1)
        p.disc(x, y, 1.25 * k)
    elif kind == 'chevron':
        p.lines([(x - 7 * k, y + 6 * k), (x, y + 0.5 * k), (x + 7 * k, y + 6 * k)], 2 * k); p.disc(x, y - 2 * k, 1.25 * k)
    elif kind == 'diamond':
        r = 6.5 * k; p.lines([(x, y - r), (x + r, y), (x, y + r), (x - r, y), (x, y - r)], 1.5 * k); p.disc(x, y, 1.25 * k)


def ring_at(p, x, y, k, size=46):
    p.ring(x, y, size / 2 * k, 2.3 * k)


def brackets_at(p, x, y, k, size=46):
    half = size / 2 * k; t, h, lip = 2.3 * k, 14.5 * k, 5 * k
    for side in (-1, 1):
        cx = x + side * half
        p.rect(min(cx, cx - side * t), y - h, max(cx, cx - side * t), y + h)
        for yy in (y - h, y + h - t):
            x0, x1 = sorted([cx, cx - side * lip]); p.rect(x0, yy, x1, yy + t)


def preview(style, y=64, k=2):
    p = Pen(); x = 128
    if style == 'default': ticks(p, x, y, k); center(p, x, y, k, 'dot')
    elif style == 't_shape': ticks(p, x, y, k, top=False); center(p, x, y, k, 'dot')
    elif style in ('dot', 'plus', 'chevron', 'diamond'): center(p, x, y, k, style)
    elif style == 'circle': ring_at(p, x, y, k); center(p, x, y, k, 'dot')
    elif style == 'brackets': brackets_at(p, x, y, k); center(p, x, y, k, 'dot')
    elif style == 'per_weapon':  # (shotgun, rail driver, launcher, hammer, side by side at the HUD's size)
        k = 1.1
        ring_at(p, 42, y, k, 46 * 1.4); center(p, 42, y, k, 'dot')
        ticks(p, 112, y, k, top=False); center(p, 112, y, k, 'dot')
        ring_at(p, 173, y, k); center(p, 173, y, k, 'dot')
        center(p, 228, y, k, 'dot')
    return finish_wide(p.img)


def scene():
    """The preview's backdrop: a dim sky over dark ground, a faint horizon and grid."""
    h, w = 128, 256
    horizon = int(h * 0.55)
    t = np.linspace(0, 1, horizon)[:, None]
    img = np.zeros((h, w, 3), np.float32)
    img[:horizon] = (np.array([70, 62, 58]) * (1 - t) + np.array([120, 84, 60]) * t)[:, None, :]
    img[horizon:] = [46, 36, 30]
    for gx in range(0, w, 32): img[horizon:, gx] += 10
    for gy in range(horizon, h, 12): img[gy] += 10
    img[horizon] += 30
    return np.clip(np.dstack([img, np.full((h, w), 255.0)]), 0, 255).astype(np.uint8)


LOCKED = ['t_shape', 'chevron', 'diamond', 'brackets']  # (the styles that unlock with the Anarchy level)


def locked(style):
    """128 x 128: the style over the scene, dimmed, with a small padlock in the corner, as the level camos' locked
    swatches (the XP card's and the stats card's next unlock)."""
    import make_swatches as sw
    bg = scene()[:, 64:192, :3].astype(np.float32)
    fg = preview(style, y=64, k=1.6)[:, 64:192].astype(np.float32)
    a = fg[..., 3:4] / 255
    img = (bg * (1 - a) + fg[..., :3] * a) * 0.55
    lock = sw.padlock(np.zeros((56, 56, 3), np.float32))  # (the padlock alone: its pixels are the non-black ones)
    mask = lock.max(axis=2) > 0
    region = img[128 - 56 - 2:126, 128 - 56 - 2:126]
    region[mask] = lock[mask]
    return np.clip(np.dstack([img, np.full((128, 128), 255.0)]), 0, 255).astype(np.uint8)


STYLES = ['default', 'per_weapon', 'dot', 'circle', 'plus', 't_shape', 'chevron', 'diamond', 'brackets']

PICTURES = [('rfac_ret_dot.tga', dot), ('rfac_ret_plus.tga', plus), ('rfac_ret_chevron.tga', chevron),
            ('rfac_ret_diamond.tga', diamond), ('rfac_ret_ring.tga', ring), ('rfac_ret_brackets.tga', brackets)]


def template_entry(cache):
    """A 32-bit (format 407) entry of the game's own: the lobby's random-map picture's."""
    iface = m.read_pack(open(os.path.join(cache, 'interface.vpp_pc'), 'rb').read())
    ie = {x[0]: x for x in iface['ents']}
    q = m.read_pack(bytes(iface['get'](ie['ui_mp_lobby_map_random.str2_pc'])))
    qe = {x[0]: x for x in q['ents']}
    t = m.peg_entries(bytes(q['get'](qe['ui_mp_lobby_map_random.cvbm_pc'])))[0]
    assert t['fmt'] == 407, t['fmt']
    return t['entry']


def write(out, pictures, template):
    gpu = bytearray(); entries = bytearray(); text = bytearray()
    for name, rgba in pictures:
        h, w = rgba.shape[:2]
        data = rgba[:, :, [2, 1, 0, 3]].tobytes()  # (BGRA)
        while len(gpu) % 16: gpu += b'\0'
        e = bytearray(template); struct.pack_into('<IHH', e, 0, len(gpu), w, h); struct.pack_into('<I', e, 0x14, 0)
        e[27] = 1; struct.pack_into('<I', e, 28, len(data))
        entries += e; gpu += data; text += name.encode() + b'\0'
    n = len(pictures); cpu = bytearray(0x18) + entries + text
    cpu[0:4] = b'GEKV'; struct.pack_into('<HH', cpu, 4, 10, 0)
    struct.pack_into('<II', cpu, 8, len(cpu), len(gpu)); struct.pack_into('<HHHH', cpu, 0x10, n, 0, n, 16)
    open(os.path.join(out, 'reticles.cpeg_pc'), 'wb').write(cpu)
    open(os.path.join(out, 'reticles.gpeg_pc'), 'wb').write(gpu)
    return len(gpu)


def main(cache, out):
    pictures = [(name, make()) for name, make in PICTURES]
    pictures += [(f'rfac_retprev_{key}.tga', preview(key)) for key in STYLES]
    pictures.append(('rfac_retprev_bg.tga', scene()))
    pictures += [(f'rfac_retlock_{key}.tga', locked(key)) for key in LOCKED]
    size = write(out, pictures, template_entry(cache))
    print(len(pictures), 'pictures', size, 'bytes:', ', '.join(n for n, _ in pictures))
    return pictures


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
