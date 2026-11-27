"""Finding the wheels of a vehicle model made elsewhere (no bpy here: boxes in, wheels out).

The pieces are given as axis-aligned boxes in the kit's axes (x across, y forward, z up), each with a name.
A wheel is found by its name (wheel, tire, rim, ...) or by its shape: round seen from the side (as long as
it is high), narrower across than that, low on the model and out at its side. Pieces whose centres are
close together (a tyre and its rim) are one wheel; any other piece inside a wheel's box (spokes, nuts, a
brake disc) goes with it. The wheels are then put in axles by how far forward they are: the first axle's
are the front wheels (they steer), the rest the rear's.
"""

import re

WHEEL_NAMES = re.compile(r"wheel|tire|tyre|rim\b|rims\b|_rim|rim_|whl|reifen|felge|roue|pneu|rueda|llanta", re.IGNORECASE)
NOT_WHEEL_NAMES = re.compile(r"steering|arch|well|fender|guard|spare|cover|mud", re.IGNORECASE)
FRONT_NAMES = re.compile(r"front|(^|[^a-z])f[lr]([^a-z]|$)|(^|[^a-z])[lr]f([^a-z]|$)", re.IGNORECASE)
REAR_NAMES = re.compile(r"rear|back|(^|[^a-z])r[lr]([^a-z]|$)|(^|[^a-z])[lr]r([^a-z]|$)|(^|[^a-z])b[lr]([^a-z]|$)", re.IGNORECASE)
# Other versions of a piece some models carry, all in place at once: damage states (base / minor / medium /
# major / destroyed), lower levels of detail, collision and shadow stand-ins. Left out when the model also has
# the piece itself.
VARIANT_NAMES = re.compile(r"(^|[._ -])(minor|medium|major|destroyed|damaged|broken|wreck|lod_?[1-9]|lod[1-9]|collision|coll|phys|physics|shadow)([._ -]|\d|$)", re.IGNORECASE)


def variants(names):
    """The names among these that are another version of a piece (see VARIANT_NAMES), when not all are."""
    out = {n for n in names if VARIANT_NAMES.search(n)}
    return out if len(out) < len(names) else set()


AXLE_LETTERS = {1: "f", 2: "fb", 3: "fcb", 4: "fgcb"}  # as the from-nothing kit names them: wheel_fl, wheel_br, ...


class Box:
    def __init__(self, key, name, lo, hi):
        self.key, self.name = key, name
        self.lo, self.hi = tuple(lo), tuple(hi)

    @property
    def centre(self):
        return tuple((a + b) / 2 for a, b in zip(self.lo, self.hi))

    @property
    def size(self):
        return tuple(b - a for a, b in zip(self.lo, self.hi))

    def inside(self, lo, hi, margin):
        return all(self.lo[i] >= lo[i] - margin and self.hi[i] <= hi[i] + margin for i in range(3))


class Wheel:
    def __init__(self, boxes):
        self.boxes = list(boxes)
        self.axle = 0
        self.front = False

    @property
    def lo(self):
        return tuple(min(b.lo[i] for b in self.boxes) for i in range(3))

    @property
    def hi(self):
        return tuple(max(b.hi[i] for b in self.boxes) for i in range(3))

    @property
    def centre(self):
        return tuple((a + b) / 2 for a, b in zip(self.lo, self.hi))

    @property
    def radius(self):
        lo, hi = self.lo, self.hi
        return max(hi[1] - lo[1], hi[2] - lo[2]) / 2

    @property
    def width(self):
        return self.hi[0] - self.lo[0]

    @property
    def keys(self):
        return [b.key for b in self.boxes]

    def name(self, axles):
        side = "l" if self.centre[0] < 0 else "r"
        letters = AXLE_LETTERS.get(axles)
        letter = letters[self.axle] if letters else f"{self.axle + 1}"
        return f"wheel_{letter}{side}"


def extents(boxes):
    lo = tuple(min(b.lo[i] for b in boxes) for i in range(3))
    hi = tuple(max(b.hi[i] for b in boxes) for i in range(3))
    return lo, hi


def wheel_like(b, lo, hi):
    """Is a piece shaped and placed as a wheel (or a wheel's tyre or rim) of a model this big?"""
    sx, sy, sz = b.size
    width, length, height = (hi[i] - lo[i] for i in range(3))
    cx, cy, cz = b.centre
    if min(sy, sz) <= 0 or height <= 0:
        return False
    round_ = min(sy, sz) / max(sy, sz) > 0.8
    narrow = 0.04 * max(sy, sz) < sx < 0.9 * max(sy, sz)
    sized = 0.08 * length < max(sy, sz) < 0.5 * length and max(sy, sz) < 0.8 * height
    low = cz < lo[2] + 0.45 * height
    side = abs(cx - (lo[0] + hi[0]) / 2) > 0.12 * width
    return round_ and narrow and sized and low and side


def find_wheels(boxes):
    """(wheels, the boxes left for the body). Wheels come sorted front to back, left before right."""
    if not boxes:
        return [], []
    lo, hi = extents(boxes)
    named = [b for b in boxes if WHEEL_NAMES.search(b.name) and not NOT_WHEEL_NAMES.search(b.name)]
    # Named pieces still have to sit low and out at a side (a "wheel" can be a steering wheel or a spare).
    candidates = [b for b in named if wheel_like(b, lo, hi)] or [b for b in boxes if wheel_like(b, lo, hi)]
    # Pieces with their centres close together are one wheel (biggest first, so a tyre takes its rim).
    candidates.sort(key=lambda b: -max(b.size[1], b.size[2]))
    wheels = []
    for b in candidates:
        r = max(b.size[1], b.size[2]) / 2
        # One wheel: close together seen from the side (y, z), and within about a radius along the axle (x): a tyre and
        # its hub or rim sit side by side on the axle, their centres apart across the vehicle.
        home = next((w for w in wheels
                     if ((w.centre[1] - b.centre[1]) ** 2 + (w.centre[2] - b.centre[2]) ** 2) ** 0.5 < 0.5 * max(r, w.radius)
                     and abs(w.centre[0] - b.centre[0]) < 1.1 * max(r, w.radius)), None)
        if home is not None:
            home.boxes.append(b)
        else:
            wheels.append(Wheel([b]))
    # Keep wheels of about the same size as the biggest few (a pebble-sized round thing isn't one).
    if wheels:
        sizes = sorted((w.radius for w in wheels), reverse=True)
        typical = sizes[min(len(sizes) - 1, 1)]
        wheels = [w for w in wheels if w.radius > 0.55 * typical]
    if len(wheels) < 2:
        return [], list(boxes)
    # Anything else inside a wheel's box (spokes, nuts, a disc) is that wheel's.
    used = {b.key for w in wheels for b in w.boxes}
    for b in boxes:
        if b.key in used:
            continue
        for w in wheels:
            if b.inside(w.lo, w.hi, 0.05 * w.radius):
                w.boxes.append(b)
                used.add(b.key)
                break
    # Axles: front to back, wheels within half a radius of each other's y on one.
    wheels.sort(key=lambda w: -w.centre[1])
    axle, last = -1, None
    for w in wheels:
        if last is None or abs(w.centre[1] - last) > 0.5 * w.radius:
            axle += 1
            last = w.centre[1]
        w.axle = axle
        w.front = axle == 0
    wheels.sort(key=lambda w: (w.axle, w.centre[0]))
    rest = [b for b in boxes if b.key not in used]
    return wheels, rest


def facing_from_names(boxes):
    """+1 if the wheels named front are further along +y than those named rear, -1 if the other way, 0 unknown."""
    front = [b.centre[1] for b in boxes if WHEEL_NAMES.search(b.name) and FRONT_NAMES.search(b.name)]
    rear = [b.centre[1] for b in boxes if WHEEL_NAMES.search(b.name) and REAR_NAMES.search(b.name) and not FRONT_NAMES.search(b.name)]
    if not front or not rear:
        return 0
    d = sum(front) / len(front) - sum(rear) / len(rear)
    return 1 if d > 0 else -1 if d < 0 else 0
