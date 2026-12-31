"""Project lightweight eyelids onto the painted eyes of the Dafeiyu head."""

import math

import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform


def prepare_face(obj):
    """Build the blink mesh on the centered, triangulated head, looking down -Y."""
    face = obj.data
    vertices = [v.co for v in face.vertices]
    surface = BVHTree.FromPolygons(vertices, [f.vertices[:] for f in face.polygons])
    uv = face.uv_layers.active.data

    def project(x, z):
        point, _, index, _ = surface.ray_cast((x, -1, z), (0, 1, 0))
        if point is None:
            raise ValueError("Expected a centered Dafeiyu face at the eyelids")
        return point, face.polygons[index]

    def sample(x, z):
        point, poly = project(x, z)
        return barycentric_transform(
            point, *(vertices[i] for i in poly.vertices),
            *(Vector((*uv[i].uv, 0)) for i in poly.loop_indices)
        ).xy

    # The original eyes are painted into the face atlas. Keep that material
    # and sample the adjacent cheek gradient and the ink of the upper lash.
    ink = sample(.315, 1.16)
    poses = {"Basis": [], "HalfBlink": [], "Blink": []}
    faces = []
    coords = []

    def strip(side, columns, rows, profile):
        for column in range(columns + 1):
            for row in range(rows + 1):
                x, opened, half, closed, texel = profile(column / columns, row / rows)
                i = len(coords)
                coords.append(texel)
                # Tuck the resting lid inside the head, preserving the exact
                # painted expression. Project the in-between shape separately
                # so the lash stays on the curved cheek during interpolation.
                for points, (z, depth) in zip(poses.values(), (opened, half, closed)):
                    point, _ = project(side * x, z)
                    point.y -= depth
                    points.append(point)
                if row and column:
                    quad = (i - rows - 2, i - 1, i, i - rows - 1)
                    faces.append(quad if side > 0 else quad[::-1])

    skin = sample(.080, .985)

    def lid(t, v):
        x = .073 + .304 * t
        u = (x - .215) / .135
        top = 1.208 - .014 * u * u
        mid = 1.092 + .013 * u * u
        bottom = 1.051 + .028 * u * u
        height = .004 - .008 * max(0, 1 - 20 * min(t, 1 - t, 1 - v))
        return (x, (top - .015 * (1 - v), -.0015), (mid + (top - mid) * v, height),
                (bottom + (top - bottom) * v, height), skin)

    def cheek(t, v):
        x = .073 + .304 * t
        u = (x - .215) / .135
        bottom = .978 + .012 * u * u
        top = 1.062 + .028 * u * u
        height = .005 - .009 * max(0, 1 - 20 * min(t, 1 - t, v))
        blush = max(.08, min(.235, x) * (1 - v * v))
        return (x, (bottom + .006 * v, -.003), (bottom + .018 * v, -.001),
                (bottom + (top - bottom) * v, height), sample(blush, .985))

    def lash(t, v):
        x = .109 + .231 * t
        u = 2 * t - 1
        width = .002 + .020 * math.sin(math.pi * t) ** .72 * (.67 + .64 * t)
        rim = width * (v - .5)
        return (x, (1.208 - .038 * u * u + rim, -.003),
                (1.095 + .013 * u * u + rim, .009), (1.055 + .028 * u * u + rim, .009), ink)

    def tip(t, v):
        x = .289 + .055 * t
        rim = (.013 - .012 * t) * v + .029 * t * t
        return x, (1.175 + rim, -.003), (1.099 + rim, .011), (1.063 + rim, .011), ink

    for side in (-1, 1):
        strip(side, 20, 8, lid)
        strip(side, 20, 5, cheek)
        strip(side, 20, 1, lash)
        strip(side, 6, 1, tip)

    mesh = bpy.data.meshes.new("BlinkLids")
    mesh.from_pydata(poses["Basis"], [], faces)
    mesh.materials.append(face.materials[0])
    layer = mesh.uv_layers.new()
    for loop in mesh.loops:
        layer.data[loop.index].uv = coords[loop.vertex_index]
    for poly in mesh.polygons:
        poly.use_smooth = True
    mesh.update()
    lids = bpy.data.objects.new(mesh.name, mesh)
    bpy.context.scene.collection.objects.link(lids)
    for name, points in poses.items():
        key = lids.shape_key_add(name=name, from_mix=False)
        for vert, point in zip(key.data, points):
            vert.co = point
    return [lids]


def animate_face(lids, clips):
    """Stash eye animation on tracks matching the armature's clip names."""
    keys = lids.data.shape_keys
    half = keys.key_blocks["HalfBlink"]
    blink = keys.key_blocks["Blink"]
    # Inclusive full-closure intervals, in frames at 24 fps.
    beats = {
        "Idle": [(30, 30), (74, 74)],
        "Sit": [(44, 44)],
        "Loading": [(28, 28)],
        "Click": [(4, 5)],
        "Dance": [(12, 12), (36, 36)],
        "Shake": [(30, 39)],
        "Land": [(2, 2)],
        "Wake": [(0, 2)],
    }
    for name, end in clips.items():
        if name == "Sleep":
            frames = {0: 1, end: 1}
        elif name in beats:
            frames = {0: 0, end: 0}
            for first, last in beats[name]:
                frames.update({first - 2: 0, first - 1: .5, first: 1, last: 1,
                               last + 1: .5, last + 2: .24, last + 3: 0})
        else:
            continue
        for frame, amount in sorted(frames.items()):
            if 0 <= frame <= end:
                half.value = 1 - abs(2 * amount - 1)
                blink.value = max(0, 2 * amount - 1)
                half.keyframe_insert("value", frame=frame)
                blink.keyframe_insert("value", frame=frame)

        anim = keys.animation_data
        action, slot = anim.action, anim.action_slot
        action.name = "Blink." + name
        anim.action = None
        track = anim.nla_tracks.new()
        track.name = name
        strip = track.strips.new(name, 0, action)
        strip.action_slot = slot
        strip.extrapolation = "NOTHING"
        track.mute = True
        half.value = blink.value = 0
