# Get In / Get Out for a vehicle made in the vehicle builder from an open-topped model, by stepping up and
# swinging in (run in Blender, in the scene set up by RFA Vehicle Animation's "Animate Getting In"). New motion:
# facing the vehicle's left side, hands on its top edge, the left foot up onto the side, a push up, the right leg
# swung over the edge into the footwell, the left leg after it, then sitting down with the game's own sitting
# motion (pc_exit_lav backwards). Get Out is the same the other way. The body goes between the LAV set's standing
# and seated poses; legs and arms are bent with a two-bone IK and keyed every frame (as rfa_ambulance_clips.py).
# Places below are in the kit's space (x across, +y forward, z up, metres), measured on the model: the seat's
# cushion at z 0.07 (its back reclined behind it), the footwell floor about -0.05, the side's top edge about 0.25
# at x -0.88, the ground about -0.83. Change them for another model.
import json
import math
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

bva = sys.modules["rfa_animation_tools.blender_vehicle_anim"]
bv = sys.modules["rfa_animation_tools.blender_vehicle"]
C = bpy.context
VEHICLE = globals().get("VEHICLE", "warthog")
root = bva.find_root(C, VEHICLE)
arm = bva.person(C)
scene = C.scene
acts = bva.clip_actions(VEHICLE)
wps = bva.waypoints(root)
K0 = root.matrix_world.copy()

# ---- the vehicle (kit space)
kit = bv._kit_objects(root, people=True)
WHEEL_ROLES = ("front wheel", "rear wheel")
G = min((K0.inverted() @ o.matrix_world @ Vector(c)).z for o in kit
        if o.type == "MESH" and o.parent is not None and o.parent.get("rfa_role") in WHEEL_ROLES for c in o.bound_box)
CUSHION = 0.07      # the seat's cushion
FLOOR = -0.05       # the footwell's floor, in front of the seat
SIDE_X = -0.88      # the side's top edge (its inner line), beside the seat
SIDE_TOP = 0.25
FOOTHOLD = -0.25    # a step on the side's outer face, half way up
SEAT_X, SEAT_Y = -0.45, 0.0
ENTER = (-1.32, 0.05)
EXIT = (-1.38, -0.05)

driver = next(o for o in kit if o.name.split(".")[0] == "driver" and (o.get("rfa_tag") is not None or o.get("rfa_point")))
# The seat: the game sits the driver with his root on this point (the vehicle's "driver" tag), so it goes on the
# cushion. (Export the vehicle again afterwards: the point is part of the model.)
driver.matrix_world = K0 @ Matrix.Translation((SEAT_X, SEAT_Y, CUSHION))
C.view_layer.update()
seat = driver.matrix_world.to_translation()


def W(x, y, z, heading):
    """A root placement (world) from the kit's space: on the point (x, y, z), facing heading degrees from +Y
    (-90 faces +x, into the vehicle from its left side)."""
    return K0 @ Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.radians(heading), 4, "Z")


def P(x, y, z):
    return K0 @ Vector((x, y, z))


wps["Enter L"].matrix_world = W(ENTER[0], ENTER[1], G, -90)
wps["Exit"].matrix_world = W(EXIT[0], EXIT[1], G, 90)
wps["Drive"].matrix_world = W(SEAT_X, SEAT_Y, CUSHION, 0)
C.view_layer.update()


# The bones the game's own player clips animate (the rest it drives itself).
_bio = sys.modules["rfa_animation_tools.blender_io"]
_NAMES = _bio.bone_names(arm)
GAME_BONES = {_NAMES[i] for i in list(range(0, 50)) + list(range(96, 108)) + list(range(109, 117)) if i < len(_NAMES)}


def rest_pose():
    for pb in arm.pose.bones:
        pb.location = (0, 0, 0)
        pb.rotation_quaternion = (1, 0, 0, 0)
        pb.scale = (1, 1, 1)


# ---- the two poses
def capture(clip, frame):
    rest_pose()
    bva.show_clip(C, root, arm, clip)
    scene.frame_set(frame)
    pose = {pb.name: (pb.location.copy(), pb.rotation_quaternion.copy()) for pb in arm.pose.bones}
    heads = {n: arm.pose.bones[n].head.copy() for n in ("Pelvis", "L-Foot", "R-Foot", "Head")}
    return pose, heads


def shift_bone(action, d, bone="Pelvis"):
    """Moves the pelvis by d (its own location axes) at every key of the action, keying it where the
    clip didn't (the Drive clip holds the pelvis still, so it has no location keys)."""
    path = 'pose.bones["%s"].location' % bone
    frames = sorted({int(round(kp.co[0])) for fc in action.fcurves if fc.data_path.startswith('pose.bones["%s"]' % bone)
                     for kp in fc.keyframe_points}) or [int(action.frame_range[0])]
    for i in range(3):
        fc = action.fcurves.find(path, index=i)
        if fc is None:
            fc = action.fcurves.new(path, index=i, action_group=bone)
            base = 0.0  # unkeyed: the rest place
            for f in frames:
                fc.keyframe_points.insert(f, base)
        for kp in fc.keyframe_points:
            kp.co[1] += d[i]
            kp.handle_left[1] += d[i]
            kp.handle_right[1] += d[i]
        fc.update()


def down_in_axes(dz, bone="Pelvis"):
    """Lowering the pelvis by dz in the armature's up, written in the pelvis's own location axes."""
    pb = arm.pose.bones[bone]
    b = pb.bone
    if b.parent:
        r = (pb.parent.matrix @ b.parent.matrix_local.inverted() @ b.matrix_local).to_3x3()
    else:
        r = b.matrix_local.to_3x3()
    return r.inverted() @ Vector((0, 0, -dz))


# The Drive clip back as the game had it (an earlier run lowered its pelvis), to take the seated pose from.
LOWER = ("Pelvis", "Spine")  # the two bones hung off the root (the game ignores the root bone's own height when seated)
for bone in ("Pelvis", "Spine", "root"):  # older runs lowered Pelvis and Spine: undone first
    key = "rfa_lowered_" + bone
    if bone == "Pelvis" and acts["drive"].get("rfa_lowered_v") is not None:
        acts["drive"][key] = list(acts["drive"]["rfa_lowered_v"])
        del acts["drive"]["rfa_lowered_v"]
    if acts["drive"].get(key) is not None:
        shift_bone(acts["drive"], [-x for x in acts["drive"][key]], bone)
        del acts["drive"][key]
standing, stand_heads = capture("exit", int(round(acts["exit"].frame_range[1])))
seated, seat_heads = capture("drive", 0)
print("root bone turned in the seated pose:", round(arm.pose.bones["root"].rotation_quaternion.angle, 3) if "root" in arm.pose.bones else None)


def flat(v):
    return Vector((v.x, v.y, 0.0))


STAND_OFF, SEAT_OFF = flat(stand_heads["Pelvis"]), flat(seat_heads["Pelvis"])

# The seat: the pelvis just above the cushion (no roof over an open top).
head_up = seat_heads["Head"].z + 0.24        # the top of his head above the seated pose's root
pelvis_up = seat_heads["Pelvis"].z
SEAT_Z = seat.z + 0.06 - pelvis_up
print("cushion", round(seat.z, 2), "head top", round(SEAT_Z + head_up, 2), "pelvis", round(SEAT_Z + pelvis_up, 2))

# The game sits him with his root on the seat's own point (the vehicle's "driver" tag), whatever the Drive
# waypoint says (the LAV's seated pose, its pelvis 0.6 m over its root, put his head through the roof). So
# the seat's root is the tag, and the seated pose's pelvis is lowered by the difference, in the Drive clip
# too, so the body sits where SEAT_Z puts it.
DROP = seat.z - SEAT_Z
bva.show_clip(C, root, arm, "drive")
scene.frame_set(0)
for bone in LOWER:
    DV = down_in_axes(DROP, bone)
    loc, rot = seated[bone]
    seated[bone] = (loc + DV, rot)
    shift_bone(acts["drive"], DV, bone)
    acts["drive"]["rfa_lowered_" + bone] = list(DV)
print("seat: root on the driver's point, pelvis lowered", round(DROP, 2))
FOOT = {"L": stand_heads["L-Foot"] - STAND_OFF, "R": stand_heads["R-Foot"] - STAND_OFF}  # ankles off the pelvis's ground point


# ---- curves through keys
def smooth(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3 - 2 * t)


def track(keys, f):
    """A value at frame f from [(frame, value)] (values: floats, Vectors or Matrices), eased between."""
    if f <= keys[0][0]:
        return keys[0][1]
    for (f0, v0), (f1, v1) in zip(keys, keys[1:]):
        if f <= f1:
            t = smooth((f - f0) / (f1 - f0)) if f1 > f0 else 1.0
            if isinstance(v0, Matrix):
                l0, r0, _ = v0.decompose()
                l1, r1, _ = v1.decompose()
                return Matrix.Translation(l0.lerp(l1, t)) @ r0.slerp(r1, t).to_matrix().to_4x4()
            if isinstance(v0, Vector):
                return v0.lerp(v1, t)
            return v0 + (v1 - v0) * t
    return keys[-1][1]


def steps(plants, f, lift=0.22):
    """A foot's ankle at frame f from its plants [(from, to, where[, lift])]: held while planted, swung up and
    over between them (by the next plant's own lift, if it has one); None before the first."""
    if f < plants[0][0]:
        return None
    for i, plant in enumerate(plants):
        a, b, where = plant[:3]
        if a <= f <= b:
            return where
        if i + 1 < len(plants) and b < f < plants[i + 1][0]:
            nxt = plants[i + 1]
            up = nxt[3] if len(nxt) > 3 else lift
            t = (f - b) / (nxt[0] - b)
            p = where.lerp(nxt[2], smooth(t))
            p.z += up * math.sin(math.pi * t) + max(0.0, nxt[2].z - where.z) * 0.3 * math.sin(math.pi * t)
            return p
    return plants[-1][2]


def foot_at(root_world, side):
    """Where the standing pose's ankle is with the root (ground point under the pelvis) there."""
    return root_world @ FOOT[side]


# ---- the IK
def rot_between(a, b):
    return a.normalized().rotation_difference(b.normalized())


def about(point, q):
    return Matrix.Translation(point) @ q.to_matrix().to_4x4() @ Matrix.Translation(-point)


def two_bone(b1, b2, b3, target_world, keep_end=True):
    """Bends b1 and b2 (pose bones) so b3's head reaches the target; b3 keeps its pose-space turn."""
    inv = arm.matrix_world.inverted()
    T = inv @ target_world
    H, K, A = b1.head.copy(), b2.head.copy(), b3.head.copy()
    M1, M2, M3 = b1.matrix.copy(), b2.matrix.copy(), b3.matrix.copy()
    l1, l2 = (K - H).length, (A - K).length
    d = T - H
    dist = max(abs(l1 - l2) + 1e-3, min((l1 + l2) * (0.985 if keep_end else 0.95), d.length))
    dn = d.normalized()
    bend = (K - H) - dn * (K - H).dot(dn)
    if bend.length < 1e-5:
        bend = Vector((0, 1, 0)) - dn * dn.y
    bn = bend.normalized()
    ca = max(-1.0, min(1.0, (l1 * l1 + dist * dist - l2 * l2) / (2 * l1 * dist)))
    a = math.acos(ca)
    K2 = H + (dn * math.cos(a) + bn * math.sin(a)) * l1
    A2 = H + dn * dist
    R1 = rot_between(K - H, K2 - H)
    A1 = K2 + R1 @ (A - K)
    R2 = rot_between(A1 - K2, A2 - K2)
    b1.matrix = about(H, R1) @ M1
    C.view_layer.update()
    b2.matrix = about(K2, R2) @ about(H, R1) @ M2
    C.view_layer.update()
    if keep_end:
        m = M3.copy()
        m.translation = A2
        b3.matrix = m
        C.view_layer.update()


CHAINS = {
    "L": ("L-Thigh", "L-Calf", "L-Foot"),
    "R": ("R-Thigh", "R-Calf", "R-Foot"),
    "LH": ("l-upperarm", "l-forearm", "L-Hand"),
    "RH": ("r-upperarm", "r-forearm", "R-Hand"),
}


# ---- the feet rolling
TOES = {"L": "L-Toe", "R": "R-Toe"}


def foot_roll(plants, f):
    """(pitch: + toes down, toe bend, heel raise in metres) for a foot at frame f from its plants."""
    if f < plants[0][0]:
        return 0.0, 0.0, 0.0
    last = len(plants) - 1
    for i, plant in enumerate(plants):
        a, b, where = plant[:3]
        if a <= f <= b:
            since = (f - a) if i > 0 else 99
            until = (b - f) if i < last else 99
            strike = -0.20 * (1 - smooth(since / 9.0))
            push = 0.42 * (1 - smooth(until / 14.0))
            return strike + push, push * 1.25, 0.10 * math.sin(push)
        if i < last and b < f < plants[i + 1][0]:
            t = (f - b) / (plants[i + 1][0] - b)
            pitch = 0.42 * (1 - smooth(t / 0.4)) - 0.20 * smooth((t - 0.35) / 0.55)
            return pitch, 0.5 * (1 - smooth(t / 0.3)), 0.0
    return 0.0, 0.0, 0.0


def ground_slope(p):
    """The ground's rise along +Y under a point (the LAV's ramp; flat elsewhere)."""
    if "surf" in globals():
        return (surf(p.y + 0.05) - surf(p.y - 0.05)) / 0.1
    return 0.0


def roll_foot(side, pitch, toe):
    fb = arm.pose.bones[CHAINS[side][2]]
    fy = (arm.matrix_world.to_3x3() @ Vector((0, 1, 0))).y
    up = math.atan(ground_slope(arm.matrix_world @ fb.head) * fy)  # toes up the slope
    fb.matrix = about(fb.head, Quaternion((1, 0, 0), up - pitch)) @ fb.matrix
    C.view_layer.update()
    tb = arm.pose.bones[TOES[side]]
    tb.matrix = about(tb.head, Quaternion((1, 0, 0), toe)) @ tb.matrix
    C.view_layer.update()


# ---- the game's own standing up from a seat (the start of pc_exit_lav), for getting up and, played backwards,
# sitting down: its bones' turns take over between the standing and seated poses
_sit_addon = sys.modules["rfa_animation_tools"]
_sit_bio = sys.modules["rfa_animation_tools.blender_io"]
_sit_rf = sys.modules["rfa_animation_tools.rfa_formats"]
SIT_FRAMES = 46          # pc_exit_lav from seated (0) to up on his feet (46), before it climbs out
SIT_SKIP = {"root", "camera-lookat", "camera", "item1", "item2", "spinebend"}


def load_sit(name="pc_exit_lav"):
    rel, pf = _sit_bio.GameFiles.find(_sit_addon.game_folder(C), _sit_bio.GameFiles.ANIMS, name + ".anim_pc")
    anim = _sit_rf.Animation.read(pf.read(name + ".anim_pc"))
    keep = (scene.frame_start, scene.frame_end, scene.render.fps)
    rest_pose()
    act = _sit_bio.apply_animation(C, arm, anim, name + " (stand up)", lambda *a: None)
    names = [pb.name for pb in arm.pose.bones if pb.name in GAME_BONES and pb.name not in SIT_SKIP]
    frames = []
    for k in range(SIT_FRAMES + 1):
        scene.frame_set(k)
        frames.append({n: arm.pose.bones[n].rotation_quaternion.copy() for n in names})
    arm.animation_data.action = None
    bpy.data.actions.remove(act)
    scene.frame_start, scene.frame_end, scene.render.fps = keep
    return frames


SIT = load_sit()


def sit_rot(name, s):
    """The game's turn for a bone, s of the way from standing (0) to seated (1)."""
    k = (1.0 - s) * SIT_FRAMES
    i = min(int(k), SIT_FRAMES - 1)
    t = k - i
    a, b = SIT[i].get(name), SIT[i + 1].get(name)
    if a is None:
        return None
    if a.dot(b) < 0:
        b = -b
    return a.slerp(b, t)


# ---- making a clip
# Twist bones hung off the collarbone, not the arm: they must turn with the arm or the skin on them stays behind.
TWIST = {"L-upperarm-twst1": "l-upperarm", "r-upperarm-twst1": "r-upperarm"}


def follow_twists(rel):
    """Each twist bone back where it was against its arm (rel: the pose before the arm was moved)."""
    for t, a in TWIST.items():
        m = arm.pose.bones[a].matrix @ rel[t]
        m.translation = arm.pose.bones[t].matrix.translation
        arm.pose.bones[t].matrix = m
        C.view_layer.update()


def keep_game_bones(action):
    """Only the bones the game's own clips animate keep keys (the others back to rest)."""
    for fc in list(action.fcurves):
        if fc.data_path.startswith('pose.bones["'):
            n = fc.data_path[len('pose.bones["'):].split('"]', 1)[0]
            if n not in GAME_BONES:
                action.fcurves.remove(fc)
    for pb in arm.pose.bones:
        if pb.name not in GAME_BONES:
            pb.location = (0, 0, 0)
            pb.rotation_quaternion = (1, 0, 0, 0)
            pb.scale = (1, 1, 1)


SPINE = (("Spine", 0.45), ("Spine1", 0.35), ("Spine2", 0.2))
LOOK = (("Neck", 0.4), ("Head", 0.6))
BODY_EXTRA = [n for n, _ in SPINE + LOOK]


def sway(f, lean_keys, look_keys):
    """The body's own motion on top of the two poses: leaning forward (radians) and looking at a point."""
    lean = track(lean_keys, f) if lean_keys else 0.0
    if abs(lean) > 1e-4:
        for n, share in SPINE:
            pb = arm.pose.bones[n]
            pb.matrix = about(pb.head, Quaternion((1, 0, 0), -lean * share)) @ pb.matrix
            C.view_layer.update()
    if look_keys:
        target, w = track(look_keys[0], f), track(look_keys[1], f)
        if w > 1e-3:
            inv = arm.matrix_world.inverted()
            head = arm.pose.bones["Head"]
            want = (inv @ target) - head.head
            want.z *= 0.6
            q = Vector((0, 1, 0)).rotation_difference(want.normalized())
            angle = min(q.angle, math.radians(55)) * w
            for n, share in LOOK:
                pb = arm.pose.bones[n]
                pb.matrix = about(pb.head, Quaternion(q.axis, angle * share)) @ pb.matrix
                C.view_layer.update()


def fix_signs(action):
    """Each bone's (and the root's) rotation keys kept on one side, so nothing turns the long way between keys."""
    groups = {}
    for fc in action.fcurves:
        if fc.data_path.endswith("rotation_quaternion"):
            groups.setdefault(fc.data_path, [None] * 4)[fc.array_index] = fc
    for fcs in groups.values():
        if None in fcs:
            continue
        n = len(fcs[0].keyframe_points)
        if any(len(fc.keyframe_points) != n for fc in fcs):
            continue
        prev = None
        for k in range(n):
            q = Quaternion([fc.keyframe_points[k].co[1] for fc in fcs])
            if prev is not None and prev.dot(q) < 0:
                for fc in fcs:
                    kp = fc.keyframe_points[k]
                    kp.co[1] = -kp.co[1]
                    kp.handle_left[1] = -kp.handle_left[1]
                    kp.handle_right[1] = -kp.handle_right[1]
                q = -q
            prev = q
        for fc in fcs:
            fc.update()


def steady_cam(offset, lag=0.06):
    """A steady follow camera, as the game's own clips have (1-2 m off the player): always the same angle
    (offset, in the vehicle's space), looking at his chest, which it follows smoothly (lag per frame)."""
    state = {"f": None, "at": None}

    def cam(f, chest):
        if state["f"] is None or f <= state["f"]:
            state["at"] = chest.copy()
        else:
            state["at"] = state["at"].lerp(chest, lag)
        state["f"] = f
        return state["at"] + offset, state["at"].copy()
    return cam


def place_camera(eye, target):
    """The camera bones: camera-lookat at the point looked at, camera (its child) at the eye (world points)."""
    inv = arm.matrix_world.inverted()
    E, T = inv @ eye, inv @ target
    # the game places the camera bones relative to where the clip has carried the player (the root bone's
    # movement so far, not its turn): take that off so the camera stays put in the world
    moved = arm.pose.bones["root"].head - arm.data.bones["root"].head_local
    E, T = E - moved, T - moved
    lb, cb = arm.pose.bones["camera-lookat"], arm.pose.bones["camera"]
    now = cb.head - lb.head
    turn = rot_between(now, E - T) if now.length > 1e-4 else Quaternion()
    m = lb.matrix.copy()
    lb.matrix = Matrix.Translation(T) @ (turn.to_matrix().to_4x4() @ m.to_3x3().to_4x4())
    C.view_layer.update()
    m = cb.matrix.copy()
    m.translation = E
    cb.matrix = m
    C.view_layer.update()
    for pb in (lb, cb):
        pb.keyframe_insert("location", frame=scene.frame_current)
        pb.keyframe_insert("rotation_quaternion", frame=scene.frame_current)


def build(clip, length, root_keys, blend_keys, feet, hands, triggers, lean_keys=None, look_keys=None, camera=None):
    """root_keys [(frame, world placement)], blend_keys [(frame, 0 standing .. 1 seated)], feet
    {"L"/"R": (plants, weight keys)}, hands {"LH"/"RH": (target keys, weight keys)}."""
    old = acts[clip]
    start_wp = wps[old["rfa_from_waypoint"]]
    arm.animation_data.action = None
    arm.parent = start_wp
    arm.matrix_parent_inverse = Matrix()
    new = bpy.data.actions.new(old.name + " new")
    for k in ("rfa_name", "rfa_vehicle", "rfa_clip", "rfa_from_waypoint", "rfa_to_waypoint", "rfa_header"):
        if k in old:
            new[k] = old[k]
    for k in [k for k in old.keys() if k.startswith("rfa_lowered_")]:
        new[k] = old[k]
    new["rfa_source"] = "step up and swing in: the LAV set's standing and seated poses, steps, hands and the game's sitting"
    if camera:
        triggers = triggers + [("camera lookat start", 2), ("camera pos start", 2),
                               ("camera lookat end", length - 2), ("camera pos end", length - 2)]
    new["rfa_triggers"] = json.dumps(sorted(triggers, key=lambda t: t[1]))
    arm.animation_data.action = new
    arm.rotation_mode = "QUATERNION"
    for pb in arm.pose.bones:
        pb.rotation_mode = "QUATERNION"
    inv_start = start_wp.matrix_world.inverted()

    # The body: standing to seated as blend_keys say, every 4 frames (bones), and the root every 2.
    prev = {}
    for f in range(0, length + 1, 4):
        s = track(blend_keys, f)
        for pb in arm.pose.bones:
            l0, r0 = standing[pb.name]
            l1, r1 = seated[pb.name]
            if r0.dot(r1) < 0:
                r1 = -r1
            q = r0.slerp(r1, s)
            if 0.0 < s < 1.0:   # the game's own getting up / sitting down in between, most in the middle
                g = sit_rot(pb.name, s)
                if g is not None:
                    if q.dot(g) < 0:
                        g = -g
                    q = q.slerp(g, math.sin(math.pi * s) ** 0.5)
            if pb.name in prev and prev[pb.name].dot(q) < 0:
                q.negate()
            prev[pb.name] = q
            pb.location = l0.lerp(l1, s)
            pb.rotation_quaternion = q
            pb.keyframe_insert("location", frame=f)
            pb.keyframe_insert("rotation_quaternion", frame=f)
    for f in range(0, length + 1, 2):
        s = track(blend_keys, f)
        off = STAND_OFF.lerp(SEAT_OFF, s)
        world = track(root_keys, f) @ Matrix.Translation(-off)
        loc, rot, _ = (inv_start @ world).decompose()
        arm.location = loc
        arm.rotation_quaternion = rot
        arm.keyframe_insert("location", frame=f)
        arm.keyframe_insert("rotation_quaternion", frame=f)

    # The limbs: bent each other frame, worked out on the body as keyed, then keyed over it.
    out = {}
    for f in range(0, length + 1):
        scene.frame_set(f)
        base = {n: arm.pose.bones[n].rotation_quaternion.copy() for c in CHAINS.values() for n in c}
        rel = {t: arm.pose.bones[a].matrix.inverted() @ arm.pose.bones[t].matrix for t, a in TWIST.items()}
        base.update({t: arm.pose.bones[t].rotation_quaternion.copy() for t in TOES.values()})
        sway(f, lean_keys, look_keys)
        for n in BODY_EXTRA:
            out.setdefault(n, []).append((f, arm.pose.bones[n].rotation_quaternion.copy(), None, 1.0))
        done = {}
        for side, (plants, weights) in feet.items():
            w = track(weights, f)
            target = steps(plants, f)
            if w > 1e-3 and target is not None:
                pitch, toe, heel = foot_roll(plants, f)
                two_bone(*(arm.pose.bones[n] for n in CHAINS[side]), target + Vector((0, 0, heel)))
                roll_foot(side, pitch, toe)
                done[side] = w
        for side, (targets, weights) in hands.items():
            w = track(weights, f)
            if w > 1e-3:
                two_bone(*(arm.pose.bones[n] for n in CHAINS[side]), track(targets, f), keep_end=False)
                done[side] = w
        for side, w in done.items():
            for n in CHAINS[side]:
                ik = arm.pose.bones[n].rotation_quaternion.copy()
                if base[n].dot(ik) < 0:
                    ik.negate()
                q = base[n].slerp(ik, w)
                out.setdefault(n, []).append((f, q, arm.pose.bones[n].location.copy() if n.endswith("Foot") else None, w))
            if side in TOES:
                n = TOES[side]
                tq = arm.pose.bones[n].rotation_quaternion.copy()
                if base[n].dot(tq) < 0:
                    tq.negate()
                out.setdefault(n, []).append((f, base[n].slerp(tq, w), None, w))
        for n, keys in out.items():  # the arms as they'll be keyed this frame, then the twist bones after them
            if keys and keys[-1][0] == f and n in ("l-upperarm", "r-upperarm", "l-forearm", "r-forearm"):
                arm.pose.bones[n].rotation_quaternion = keys[-1][1]
        C.view_layer.update()
        follow_twists(rel)
        if camera:
            eye, target = camera(f, arm.matrix_world @ arm.pose.bones["Spine2"].head)
            place_camera(eye, target)
        for t in TWIST:
            out.setdefault(t, []).append((f, arm.pose.bones[t].rotation_quaternion.copy(), None, 1.0))
    for n, keys in out.items():
        pb = arm.pose.bones[n]
        for f, q, loc, w in keys:
            pb.rotation_quaternion = q
            pb.keyframe_insert("rotation_quaternion", frame=f)
    fix_signs(new)
    keep_game_bones(new)
    arm.animation_data.action = None
    name = old.name
    bpy.data.actions.remove(old)
    new.name = name
    return new


# ---- the clip's camera: outside the left side, behind and above him, on his chest
cam = steady_cam(K0.to_3x3() @ Vector((-2.0, -1.5, 1.0)))

FH = lambda side, y: P(-0.99, y, FOOTHOLD) + Vector((0, 0, FOOT[side].z))     # the foothold on the side's face
FW = lambda side, x, y: P(x, y, FLOOR) + Vector((0, 0, FOOT[side].z))         # the footwell floor
EDGE = lambda y: P(SIDE_X, y, SIDE_TOP)                                       # the side's top edge, held

# ---- seated: feet on the footwell floor ahead of the seat (knees up: the seat is low), hands on the wheel
FEET_Z = -0.12
SEATED_FOOT = {"L": P(-0.58, 0.55, FEET_Z) + Vector((0, 0, FOOT["L"].z)),
               "R": P(-0.32, 0.55, FEET_Z) + Vector((0, 0, FOOT["R"].z))}
WHEEL = {"LH": P(-0.60, 0.32, 0.44), "RH": P(-0.30, 0.32, 0.44)}   # the steering wheel's rim (left and right)

# ---- Get In (60 frames a second): about 2.5 seconds
E = W(ENTER[0], ENTER[1], G, -90)                          # at the side, facing it
UP = W(-1.10, 0.05, FOOTHOLD, -90)                        # up, standing on the foothold
OVER = W(-0.80, 0.10, 0.05, -45)                          # over the edge, turning to face forward
IN = W(-0.55, 0.15, FLOOR, 0)                             # standing in the footwell
SEAT = W(SEAT_X, SEAT_Y, CUSHION, 0)
enter = build(
    "enter", 150,
    [(0, E), (34, E), (58, UP), (84, OVER), (100, IN), (136, SEAT), (150, SEAT)],
    [(0, 0.0), (100, 0.0), (134, 1.0), (150, 1.0)],
    {"L": ([(0, 14, foot_at(E, "L")), (30, 60, FH("L", 0.02), 0.15), (102, 118, FW("L", -0.62, 0.42), 0.55),
            (132, 150, SEATED_FOOT["L"], 0.05)],
           [(0, 1.0), (150, 1.0)]),
     "R": ([(0, 62, foot_at(E, "R")), (86, 118, FW("R", -0.36, 0.38), 0.75), (128, 150, SEATED_FOOT["R"], 0.05)],
           [(0, 1.0), (150, 1.0)])},
    {"LH": ([(8, EDGE(-0.20)), (96, EDGE(-0.20)), (110, EDGE(-0.25)), (128, WHEEL["LH"]), (150, WHEEL["LH"])],
            [(4, 0.0), (14, 1.0), (96, 1.0), (112, 0.3), (130, 1.0), (150, 1.0)]),
     "RH": ([(8, EDGE(0.32)), (70, EDGE(0.32)), (90, P(-0.62, 0.55, 0.45)), (124, WHEEL["RH"]), (150, WHEEL["RH"])],
            [(4, 0.0), (14, 1.0), (72, 1.0), (88, 0.5), (104, 0.4), (126, 1.0), (150, 1.0)])},
    [],
    lean_keys=[(0, 0.0), (14, 0.15), (34, 0.3), (58, 0.45), (84, 0.35), (100, 0.15), (120, 0.0), (150, 0.0)],
    look_keys=([(0, EDGE(0.1)), (30, FH("L", 0.02)), (60, FW("R", -0.36, 0.38)), (100, P(-0.45, 1.2, 0.6))],
               [(0, 0.6), (30, 0.7), (60, 0.6), (100, 0.3), (130, 0.0)]),
    camera=cam)

# ---- Get Out: about 2.5 seconds
D = SEAT
IN_OUT = W(-0.55, 0.10, FLOOR, 90)                         # stood up in the footwell, facing out
OVER_OUT = W(-0.82, 0.02, 0.05, 90)
UP_OUT = W(-1.12, 0.0, FOOTHOLD, 90)                       # out on the foothold
X = W(EXIT[0], EXIT[1], G, 90)
exit_ = build(
    "exit", 150,
    [(0, D), (14, D), (40, IN_OUT), (64, OVER_OUT), (84, UP_OUT), (112, X), (150, X)],
    [(0, 1.0), (12, 1.0), (40, 0.0), (150, 0.0)],
    {"L": ([(0, 14, SEATED_FOOT["L"]), (30, 50, FW("L", -0.60, 0.20), 0.08), (66, 90, FH("L", 0.10), 0.55),
            (114, 150, foot_at(X, "L"), 0.12)],
           [(0, 1.0), (150, 1.0)]),
     "R": ([(0, 18, SEATED_FOOT["R"]), (32, 82, FW("R", -0.50, -0.05), 0.08), (104, 150, foot_at(X, "R"), 0.75)],
           [(0, 1.0), (150, 1.0)])},
    {"RH": ([(0, WHEEL["RH"]), (10, WHEEL["RH"]), (36, EDGE(0.30)), (96, EDGE(0.30))],
            [(0, 1.0), (10, 1.0), (24, 0.3), (42, 1.0), (96, 1.0), (110, 0.0)]),
     "LH": ([(0, WHEEL["LH"]), (14, WHEEL["LH"]), (36, EDGE(-0.25)), (108, EDGE(-0.25))],
            [(0, 1.0), (14, 1.0), (26, 0.3), (42, 1.0), (106, 1.0), (120, 0.0)])},
    [],
    lean_keys=[(0, 0.0), (20, 0.2), (40, 0.35), (64, 0.45), (84, 0.4), (112, 0.15), (130, 0.0), (150, 0.0)],
    look_keys=([(0, EDGE(0.0)), (50, FH("L", 0.10)), (90, foot_at(X, "R")), (120, P(-2.5, 0.0, G + 1.6))],
               [(0, 0.3), (30, 0.6), (90, 0.6), (120, 0.2), (140, 0.0)]),
    camera=cam)

# ---- Drive: sitting, feet on the footwell floor, hands on the wheel (the game's state while driving)
drive = build(
    "drive", 160,
    [(0, SEAT), (160, SEAT)],
    [(0, 1.0), (160, 1.0)],
    {"L": ([(0, 160, SEATED_FOOT["L"])], [(0, 1.0), (160, 1.0)]),
     "R": ([(0, 160, SEATED_FOOT["R"])], [(0, 1.0), (160, 1.0)])},
    {"LH": ([(0, WHEEL["LH"]), (160, WHEEL["LH"])], [(0, 1.0), (160, 1.0)]),
     "RH": ([(0, WHEEL["RH"]), (160, WHEEL["RH"])], [(0, 1.0), (160, 1.0)])},
    [],
    look_keys=([(0, P(-0.45, 3.0, 0.8)), (160, P(-0.45, 3.0, 0.8))], [(0, 0.3), (160, 0.3)]))

scene.timeline_markers.clear()
bva.show_clip(C, root, arm, "enter")
print("made: Get In 0-150, Get Out 0-150, Drive 0-160; ground", round(G, 2), "seat (kit)", (SEAT_X, SEAT_Y, CUSHION))
