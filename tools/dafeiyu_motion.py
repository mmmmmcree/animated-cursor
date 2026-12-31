"""Build the crown and bowl armature and in-place NLA actions in Blender 4.5.

Use after centering the meshes. The model faces -Y with its soles at Z=0.
Names L/R follow the source ArmSkin objects, as seen from the front.
"""

from math import cos, hypot, radians, sin, tau

import bpy
from mathutils import Euler, Matrix, Vector


# At 24 fps. The final frame of a loop duplicates frame zero.
CLIPS = {
    "Idle": 96, "Walk": 24, "Run": 16,
    "Click": 24, "Dance": 48, "Shake": 50,
    "Sit": 72, "Sleep": 84, "Loading": 48, "Wake": 8,
    "JumpPrep": 4, "Jump": 10, "Land": 6, "Turn": 6,
    "Roll": 12, "Spin": 12,
}
SIDES = ((-1, ".L"), (1, ".R"))


def create_rig():
    """Return an identity-transform armature with pivots in the bind pose."""
    if bpy.context.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    data = bpy.data.armatures.new("Dafeiyu")
    rig = bpy.data.objects.new("Dafeiyu", data)
    bpy.context.scene.collection.objects.link(rig)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")

    def bone(name, parent, head, tip):
        joint = data.edit_bones.new(name)
        joint.head, joint.tail = head, tip
        if parent:
            joint.parent = data.edit_bones[parent]

    bone("Root", None, (0, 0, 0), (0, 0, .40))
    bone("Body", "Root", (0, 0, .40), (0, .01, .91))
    bone("Head", "Body", (0, .01, .91), (0, .055, 1.84))
    bone("Ahoge", "Head", (0, .055, 1.84), (-.24, .05, 2.02))
    bone("Hair.Back", "Head", (0, .47, 1.12), (0, .57, .36))
    bone("Skirt", "Body", (0, 0, .64), (0, -.25, .20))
    bone("Tail", "Body", (0, .225, .42), (.47, .44, .27))
    bone("Fluke", "Tail", (.47, .44, .27), (.67, .51, .27))
    for s, side in SIDES:
        bone("Hair" + side, "Head", (s * .43, .04, 1.08), (s * .54, .04, .40))
        bone("Fin" + side, "Head", (s * .44, .045, 1.17), (s * .79, .08, 1.18))
        bone("Arm" + side, "Body", (s * .145, -.035, .80), (s * .36, -.23, .49))
        # Parent both legs to Root so the shoes stay planted during torso sways.
        ankle = (s * .125, -.01, .115)
        bone("Leg" + side, "Root", (s * .115, 0, .34), ankle)
        bone("Foot" + side, "Leg" + side, ankle, (s * .125, -.14, .04))

    bpy.ops.object.mode_set(mode="OBJECT")
    data.display_type = "STICK"
    rig.show_in_front = True
    return rig


def _step(key, side, pitch, toe, clearance, seat):
    """Roll the shoe against the floor, taking the hip and ankle arcs into account."""
    a, b = radians(pitch), radians(toe)
    ankle_lift = .225 * (1 - cos(a)) - .010 * sin(a)
    # The outsole in profile is approximately a flattened ellipse, offset
    # forward of the ankle. Keep its lowest point at the requested clearance.
    sole_lift = .110 * (1 - cos(b)) - .032 * sin(b) + .017 - hypot(.100 * sin(b), .017 * cos(b))
    key("Leg" + side, pitch, offset=(0, -.075 * seat, clearance - ankle_lift - sole_lift))
    key("Foot" + side, toe - pitch)


def _pose(key, name, u):
    # Angles in degrees around the parent-aligned X (nod), Y (lean), Z (turn).
    # Ground travel, aerial trajectory, wheel tilt and spins belong to the app.
    t = tau * u
    beat, stride = sin(t), cos(t)
    bounce = (1 - cos(2 * t)) / 2
    lag = sin(t - .72)
    lift = slide = bend = lean = turn = 0
    nod, tilt, look = -7, 0, 0
    reach = spread = wave = 0
    swing = kick = step = toe = clearance = seat = 0
    drift = trail = flutter = 0
    wag, flick = beat, lag

    if name == "Idle":
        # Breathe twice, then glance to the side and tip one fin.
        peek = max(0, -beat) ** 4
        lift, lean = .026 * bounce, 1.4 * stride
        nod, tilt, look = -6 - 3 * bounce, 2 * lag - 6 * peek, 4 * beat + 12 * peek
        reach, spread = 3 * bounce, 3 + 4 * bounce
        drift, flutter = lag, .4 * sin(2 * t - .6) + peek
    elif name in {"Walk", "Run"}:
        fast = name == "Run"
        # The two contacts straddle each passing pose. Opposite shoulders
        # follow the feet while the face stays focused ahead.
        lift, lean = (.050 if fast else .026) * (1 - bounce), -3 * beat
        bend, turn = (4 if fast else 1), (-8 if fast else -5) * stride
        nod = (-15 if fast else -9) + 2.5 * sin(2 * t - .6)
        tilt, look = 2 * beat, -.70 * turn
        kick, step = (42 if fast else 26) * stride, (.085 if fast else .05) * beat
        toe = (.45 if fast else .32) * kick
        reach, swing, spread = (9, 21 * stride, 17) if fast else (6, 14 * stride, 10)
        drift, trail = 1.2 * lag, (1.8 if fast else .8) + .4 * cos(2 * t - .8)
        flutter, wag, flick = sin(2 * t - 1), sin(2 * t - .6), sin(2 * t - 1.4)
    elif name in {"Sit", "Sleep", "Loading", "Wake"}:
        wake = sin(t / 2) if name == "Wake" else 0
        seat = 1 - u * u * (3 - 2 * u) if name == "Wake" else 1
        drowsy = seat if name in {"Sleep", "Wake"} else 0
        lift = (-.089 + .017 * bounce) * seat + .025 * wake
        bend, lean = 2 * drowsy, -2 * drowsy
        nod = -7 + (9 + 3 * stride) * drowsy - 7 * wake
        tilt = -9 * drowsy + 3 * beat * seat
        look = (14 if name == "Loading" else 6) * lag * (seat - drowsy)
        reach, spread = 16 * seat + 12 * wake, 4 * seat + 46 * wake
        drift, flutter = .55 * lag, .35 * beat - drowsy
        wag, flick = .40 * beat, .5 * lag
    elif name == "Click":
        # Dip, lift the right hand, wave twice and let the hair settle last.
        up = sin(t / 2) ** 2
        raised = min(1, 2 * up)
        pulse = -sin(3 * t) * raised
        lift, lean = .052 * up - .040 * bounce, -5 * up
        nod, tilt, look = -7 + 4 * pulse, -5 * up, 11 * up
        reach, spread, wave = 9 * up, 8 * up, 53 * raised + 13 * pulse
        drift, flutter = 1.4 * up, 1.5 * pulse
        wag, flick = sin(2 * t) * up, sin(2 * t - .8) * up
    elif name == "Dance":
        # Two alternating side kicks, hand on the kicking side goes high.
        slide, lean, turn = -.052 * beat, -4 * beat, 5 * beat
        lift = .048 * bounce
        nod, tilt, look = -8 + 4 * sin(2 * t), 10 * beat, -15 * beat
        reach, spread, swing = 13 * bounce, 25 * bounce, 7 * beat
        drift, trail, flutter = 1.6 * lag, bounce, sin(2 * t - .5)
        wag, flick = sin(2 * t), sin(2 * t - .9)
    elif name == "Shake":
        # The runtime spins the whole character and tips it onto its side.
        wobble = sin(4 * t) * sin(t / 2)
        flop = max(0, -beat) ** 2
        nod, tilt, look = -7 + 6 * flop, 6 * wobble, 14 * wobble
        reach, spread = 15 * sin(t / 2), 34 * sin(t / 2)
        kick, clearance = 25 * wobble, .045 * flop
        drift, flutter = 2 * wobble, sin(4 * t - .5)
        wag, flick = sin(3 * t), sin(3 * t - .8)
    elif name in {"JumpPrep", "Jump", "Land"}:
        arc = sin(t / 2)
        crouch = u if name == "JumpPrep" else 1 - u if name == "Land" else 0
        lift, bend = -.055 * crouch, 3 * crouch
        nod = -7 + 9 * crouch
        reach, spread = -7 * crouch, 16 * crouch
        trail, flutter = -.6 * crouch, -crouch
        if name == "Jump":
            reach, spread = 17 * arc, 43 * arc
            kick, clearance, toe = 34 * arc, .065 * arc, 13 * arc
            nod, trail, flutter = -7 - 8 * beat, 1.8 * arc, arc
    elif name in {"Turn", "Roll", "Spin"}:
        arc = sin(t / 2)
        reach, spread = 8 * arc, 30 * arc
        tilt, drift, flutter = -6 * arc, 1.6 * arc, arc
        if name == "Roll":
            nod, clearance, trail = -7 + 17 * arc, .063 * arc, 1.4 * arc
        elif name == "Turn":
            look, turn = 13 * arc, 6 * arc
            kick, toe = 20 * arc, 7 * arc
    else:
        raise ValueError(name)

    key("Body", bend, lean, turn, offset=(slide, 0, lift))
    key("Head", nod, tilt, look)
    # Counter-rotate the hanging parts against head movement. The tips and
    # rear curls follow later and the fluke leads back into the next stroke.
    key("Skirt", -8 * seat - bend + 2 * trail, -.6 * lean + 1.6 * drift, -.35 * turn,
        offset=(0, 0, .033 * seat))
    key("Tail", 3 * wag, -6 - 8 * wag - 4 * seat - lean, 6 * flick)
    key("Fluke", 9 * flick, -12 * flick, 11 * wag)
    key("Hair.Back", -.7 * nod + 4 * trail, -.45 * tilt + 3 * drift, -.55 * look)
    key("Ahoge", 9 * flutter, 10 * drift, 8 * flick)
    for s, side in SIDES:
        key("Hair" + side, -.7 * nod + 4 * trail, -.55 * tilt + 3 * drift - 2 * s * trail, -.4 * look)
        key("Fin" + side, 3 * drift, -s * (7 * flutter + 2 * drift * s), 3 * s * trail)
        high = max(0, s * beat) ** 2 if name == "Dance" else 0
        raise_arm = 20 * high + (wave if s > 0 else 0)
        key("Arm" + side, -reach - s * swing - .24 * raise_arm, -s * (6 + spread + raise_arm))
        _step(key, side, -60 * seat + s * kick - 34 * high,
              -24 * seat + s * toe - 17 * high, clearance + max(0, s * step) + .090 * high, seat)


def animate(rig):
    """Create one muted NLA track per clip for glTF NLA_TRACKS export."""
    scene = bpy.context.scene
    scene.render.fps, scene.render.fps_base = 24, 1
    scene.frame_start, scene.frame_end = 0, max(CLIPS.values())
    bones = rig.pose.bones
    rest = {b.name: b.bone.matrix_local.to_quaternion() for b in bones}
    anim = rig.animation_data_create()

    def key(name, pitch=0, roll=0, yaw=0, *, offset=None):
        # Convert parent-space axes to the actual rest orientation of each bone.
        bone = bones[name]
        basis = rest[name]
        rotation = Euler(tuple(map(radians, (pitch, roll, yaw)))).to_quaternion()
        bone.rotation_quaternion = basis.inverted() @ rotation @ basis
        bone.keyframe_insert("rotation_quaternion", frame=frame, group=name)
        if offset is not None:
            bone.location = basis.inverted() @ Vector(offset)
            bone.keyframe_insert("location", frame=frame, group=name)

    for name, length in CLIPS.items():
        stride = 1 if length <= 16 else 2
        for frame in range(0, length + 1, stride):
            _pose(key, name, frame / length)
        action, slot = anim.action, anim.action_slot
        action.name = name
        anim.action = None
        track = anim.nla_tracks.new()
        track.name = name
        strip = track.strips.new(name, 0, action)
        strip.action_slot = slot
        strip.extrapolation = "NOTHING"
        track.mute = True

    for bone in bones:
        bone.matrix_basis = Matrix.Identity(4)
    scene.frame_set(0)
