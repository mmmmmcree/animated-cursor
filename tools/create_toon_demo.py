"""Build Orbit, the self-contained skinned GLB used to exercise the Toon renderer.

Blender 4.5 LTS, from the repository root:
blender -b --factory-startup -P tools/create_toon_demo.py -- build-review/toon-demo/Orbit.glb
"""

import json
import math
from pathlib import Path
import struct
import sys

import bpy
from mathutils import Euler, Matrix, Vector


if not bpy.app.background or "--" not in sys.argv or not sys.argv[sys.argv.index("--") + 1:]:
    raise SystemExit("Run Blender headlessly with -- path/to/Orbit.glb")

output = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
if output.suffix.lower() != ".glb":
    raise ValueError("Expected a .glb destination")
output.parent.mkdir(parents=True, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.fps = 24
scene.frame_start = 0
scene.frame_end = 48


def paint(name, hex_color, metal=0.0):
    def linear(v):
        s = v / 255
        return ((s + 0.055) / 1.055) ** 2.4 if s > 0.04045 else s / 12.92

    mat = bpy.data.materials.new(name)
    mat.diffuse_color = [linear(v) for v in bytes.fromhex(hex_color)] + [1.0]
    mat.metallic = metal
    mat.roughness = 0.42
    mat.use_backface_culling = True
    return mat


ceramic = paint("Face porcelain", "E3FFF7")
teal = paint("Cloth seafoam", "32CAB5")
graphite = paint("Visor", "122344")
steel = paint("Metal joints", "465978", 0.60)
orange = paint("Cloth tangerine", "FF9045")
blush = paint("Face blush", "FF8088")
aqua = paint("Eye LED", "74FFEF")


def add_object(name, data):
    obj = bpy.data.objects.new(name, data)
    scene.collection.objects.link(obj)
    return obj


# Parallel rest axes on every joint make the local rig easy to inspect.
# Blender's +Z becomes the vertical +Y axis in the exported file.
armature = bpy.data.armatures.new("Orbit")
rig = add_object("Orbit", armature)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode="EDIT")


def joint(name, center, parent=None):
    bone = armature.edit_bones.new(name)
    bone.head = center
    bone.tail = bone.head + Vector((0, 0, 0.17))
    if parent:
        bone.parent = armature.edit_bones[parent]


joint("Base", (0, 0, 0))
joint("Shell", (0, 0, 0.41), "Base")
joint("Helmet", (0, 0, 1.14), "Shell")
joint("Beacon", (0, 0.06, 2.16), "Helmet")
for sign, suffix in ((-1, ".L"), (1, ".R")):
    joint("Glove" + suffix, (sign * 0.49, 0, 0.87), "Shell")
    joint("Boot" + suffix, (sign * 0.236, 0, 0.43), "Base")
bpy.ops.object.mode_set(mode="OBJECT")


def spow(x, exponent):
    return math.copysign(abs(x) ** exponent, x)


class Parts:
    """A mesh of joined rounded shells, weighted rigidly at the mechanical joints."""

    def __init__(self):
        self.verts = []
        self.faces = []
        self.materials = []
        self.groups = {}

    def shell(self, bone, material, center, radii, rings=5, sides=10, power=0.76, angle=0):
        start = len(self.verts)
        rot = Matrix.Rotation(math.radians(angle), 3, "Y")
        center = Vector(center)

        def point(x, y, z):
            self.verts.append(center + rot @ Vector((x * radii[0], y * radii[1], z * radii[2])))

        point(0, 0, -1)
        for row in range(1, rings):
            latitude = math.pi * (row / rings - 0.5)
            r = spow(math.cos(latitude), power)
            for k in range(sides):
                t = math.tau * k / sides
                point(r * spow(math.cos(t), power), r * spow(math.sin(t), power),
                      spow(math.sin(latitude), power))
        point(0, 0, 1)
        end = len(self.verts) - 1
        self.groups.setdefault(bone, []).extend(range(start, end + 1))

        face_start = len(self.faces)
        for k in range(sides):
            i, j = start + 1 + k, start + 1 + (k + 1) % sides
            self.faces.append((start, j, i))
            for _ in range(rings - 2):
                self.faces.append((i, j, j + sides, i + sides))
                i += sides
                j += sides
            self.faces.append((i, j, end))
        self.materials.extend([material] * (len(self.faces) - face_start))

    def helmet(self):
        # One continuous shell. Shared loops at the visor rim avoid coplanar
        # surfaces and ragged seams when the avatar is only 100 pixels high.
        loops = (
            (0.535, 0.36, 0.30, ceramic),
            (0.450, 0.61, 0.45, ceramic),
            (0.300, 0.75, 0.52, ceramic),
            (0.120, 0.81, 0.58, ceramic),
            (-0.12, 0.81, 0.58, ceramic),
            (-0.31, 0.79, 0.56, ceramic),
            (-0.44, 0.76, 0.52, ceramic),
            (-0.51, 0.72, 0.48, ceramic),
            (-0.56, 0.66, 0.43, teal),
            (-0.57, 0.65, 0.42, teal),
            (-0.61, 0.63, 0.40, graphite),
            (-0.66, 0.50, 0.31, graphite),
            (-0.697, 0.16, 0.12, graphite),
        )
        sides = 24
        start = len(self.verts)
        self.verts.append(Vector((0, 0.56, 1.69)))
        for depth, rx, rz, mat in loops:
            base = len(self.verts)
            for k in range(sides):
                t = math.tau * k / sides
                self.verts.append(Vector((rx * spow(math.cos(t), 0.71), depth,
                                          1.69 + rz * spow(math.sin(t), 0.71))))
                i, j = base + k, base + (k + 1) % sides
                if base == start + 1:
                    self.faces.append((start, j, i))
                else:
                    self.faces.append((i - sides, j - sides, j, i))
                self.materials.append(mat)
        end = len(self.verts)
        self.verts.append(Vector((0, -0.702, 1.69)))
        for k in range(sides):
            self.faces.append((end - sides + k, end - sides + (k + 1) % sides, end))
            self.materials.append(graphite)
        self.groups["Helmet"] = list(range(start, end + 1))

    def build(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.verts, [], self.faces)
        obj = add_object(name, mesh)
        palette = list(dict.fromkeys(self.materials))
        for mat in palette:
            mesh.materials.append(mat)
        for poly, mat in zip(mesh.polygons, self.materials):
            poly.material_index = palette.index(mat)
            poly.use_smooth = True
        for bone, indices in self.groups.items():
            obj.vertex_groups.new(name=bone).add(indices, 1.0, "REPLACE")
        obj.parent = rig
        obj.modifiers.new("Skin", "ARMATURE").object = rig
        return obj


parts = Parts()
eyes = Parts()
parts.shell("Shell", teal, (0, 0, 0.739), (0.47, 0.37, 0.39), 6, 12, 0.68)
parts.shell("Shell", ceramic, (0, -0.19, 0.73), (0.35, 0.235, 0.31), 5, 12, 0.67)
parts.shell("Shell", orange, (0, -0.424, 0.76), (0.086, 0.026, 0.086), 4, 8, 0.46, 45)
parts.shell("Shell", orange, (0, 0, 1.073), (0.46, 0.38, 0.104), 4, 12)
parts.helmet()
parts.shell("Beacon", steel, (0, 0, 2.336), (0.038, 0.038, 0.18), 4, 6)
parts.shell("Beacon", orange, (0, 0, 2.518), (0.132, 0.132, 0.132), 6, 10, 1)

for sign, suffix in ((-1, ".L"), (1, ".R")):
    parts.shell("Helmet", steel, (sign * 0.788, 0, 1.66), (0.124, 0.257, 0.265), 5, 8)
    parts.shell("Helmet", orange, (sign * 0.87, 0, 1.66), (0.10, 0.209, 0.221), 5, 8)
    eyes.shell("Helmet", aqua, (sign * 0.255, -0.699, 1.748), (0.073, 0.046, 0.149), 6, 8)
    parts.shell("Helmet", blush, (sign * 0.413, -0.66, 1.548), (0.10, 0.038, 0.040), 4, 8)
    parts.shell("Helmet", aqua, (sign * 0.049, -0.696, 1.583), (0.064, 0.027, 0.022), 4, 8, 0.8, -sign * 23)
    glove = "Glove" + suffix
    parts.shell(glove, steel, (sign * 0.54, 0, 0.825), (0.103, 0.13, 0.19), 4, 8, angle=-sign * 24)
    parts.shell(glove, ceramic, (sign * 0.66, -0.018, 0.64), (0.162, 0.167, 0.20), 5, 8, angle=-sign * 28)
    parts.shell(glove, teal, (sign * 0.623, 0, 0.736), (0.174, 0.18, 0.067), 4, 8, angle=-sign * 28)
    boot = "Boot" + suffix
    parts.shell(boot, steel, (sign * 0.236, 0, 0.337), (0.12, 0.12, 0.176), 4, 8)
    parts.shell(boot, orange, (sign * 0.244, -0.061, 0.154), (0.20, 0.284, 0.154), 6, 10, 0.65)
    parts.shell(boot, graphite, (sign * 0.244, -0.064, 0.05), (0.201, 0.283, 0.05), 4, 10, 0.59)
parts.build("Suit")

# A second, very small skinned mesh keeps the Blink morph target compact.
display = eyes.build("LEDs")
display.shape_key_add(name="Basis")
blink = display.shape_key_add(name="Blink")
for point in blink.data:
    p = point.co
    origin = math.copysign(0.255, p.x)
    p.x = origin + (p.x - origin) * 1.42
    p.z = 1.724 + (p.z - 1.748) * 0.13


def pose(frame, bone, *, tilt=0, turn=0, roll=0, lift=0, slide=0):
    joint = rig.pose.bones[bone]
    # The local +Y axis points upward, and +Z points toward the viewer.
    joint.rotation_quaternion = Euler(tuple(map(math.radians, (tilt, turn, roll)))).to_quaternion()
    joint.location = (slide, lift, 0)
    joint.keyframe_insert("rotation_quaternion", frame=frame)
    joint.keyframe_insert("location", frame=frame)


def stash(obj, name):
    anim = obj.animation_data
    action = anim.action
    slot = anim.action_slot
    anim.action = None
    track = anim.nla_tracks.new()
    track.name = name
    strip = track.strips.new(name, 0, action)
    strip.action_slot = slot
    strip.extrapolation = "NOTHING"
    track.mute = True


def keyframe(frame, name, length):
    phase = math.tau * frame / length
    sway, stride = math.sin(phase), math.cos(phase)
    if name == "Idle":
        pose(frame, "Shell", lift=0.023 * (1 - stride), roll=2 * sway)
        pose(frame, "Helmet", tilt=-10 + 3 * stride, turn=8 * sway, roll=4 * sway)
        pose(frame, "Beacon", roll=12 + 7 * math.sin(phase - 0.6))
        for s, suffix in ((-1, ".L"), (1, ".R")):
            pose(frame, "Glove" + suffix, roll=s * (6 - 6 * stride))
    elif name == "Run":
        pose(frame, "Base", lift=0.104 * sway * sway)
        pose(frame, "Shell", tilt=10, turn=-13 * stride, roll=6 * sway)
        pose(frame, "Helmet", tilt=-17 - 4 * math.cos(2 * phase), turn=8 * stride)
        pose(frame, "Beacon", roll=16 * math.sin(phase - 0.6))
        for s, suffix in ((-1, ".L"), (1, ".R")):
            pose(frame, "Glove" + suffix, tilt=52 * stride * s, roll=9 * s)
            # Pivot at the heel/toe without driving either sole into the ground.
            foot = "Boot" + suffix
            tilt = -39 * stride * s
            angle = math.radians(tilt)
            height = min(0.43 + (parts.verts[i].z - 0.43) * math.cos(angle)
                         + parts.verts[i].y * math.sin(angle) for i in parts.groups[foot])
            pose(frame, foot, tilt=tilt, lift=-height + 0.095 * max(0, -s * sway))
    elif name == "Click":
        jump = math.sin(phase / 2) ** 4
        pose(frame, "Base", lift=jump * 0.32)
        pose(frame, "Shell", roll=-10 * jump, lift=-0.065 * math.sin(phase) ** 2)
        pose(frame, "Helmet", tilt=-7 - 8 * jump, turn=14 * jump)
        pose(frame, "Beacon", roll=7 + 21 * sway)
        for s, suffix in ((-1, ".L"), (1, ".R")):
            pose(frame, "Glove" + suffix, roll=s * (6 + 67 * jump), tilt=-30 * jump)
            pose(frame, "Boot" + suffix, roll=27 * jump * s)


for name, length in (("Idle", 48), ("Run", 16), ("Click", 12)):
    for bone in rig.pose.bones:
        bone.matrix_basis = Matrix.Identity(4)
    for frame in range(0, length + 1, 2):
        keyframe(frame, name, length)
    stash(rig, name)

for frame, value in ((0, 0), (18, 0), (20, 1), (22, 0), (48, 0)):
    blink.value = value
    blink.keyframe_insert("value", frame=frame)
stash(display.data.shape_keys, "Idle")

for bone in rig.pose.bones:
    bone.matrix_basis = Matrix.Identity(4)
scene.frame_set(0)
bpy.ops.export_scene.gltf(
    filepath=str(output), export_format="GLB", export_animation_mode="NLA_TRACKS",
    export_frame_step=2, export_morph_normal=False,
    export_optimize_animation_keep_anim_armature=False,
)
data = output.read_bytes()
size = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + size])
print(output, len(data), "bytes")
clips = {a["name"]: a["channels"] for a in doc.get("animations", [])}
if set(clips) != {"Idle", "Run", "Click"} or not doc.get("skins"):
    raise RuntimeError("Incomplete GLB skin or animation export")
if not any(c["target"]["path"] == "weights" for c in clips["Idle"]):
    raise RuntimeError("Missing Blink track")
for name, channels in clips.items():
    print(name, len(channels), "channels")
