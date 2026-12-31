"""Rebuild the animated DeepSeek cursor with Blender 4.5 LTS.

    blender -b --factory-startup --disable-autoexec --python-exit-code 1 -P tools/rig_dafeiyu.py

The input is an authored pair of figures. Keep their headwear-specific sculpts
and the shorter (hidden) skull, sharing the entire visible face and body.
"""

import json
from pathlib import Path
import struct
import sys

import bmesh
import bpy
from mathutils import Matrix

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from dafeiyu_motion import CLIPS, animate, create_rig
from dafeiyu_blink import animate_face, prepare_face

SOURCE = ROOT / "resources/models/dafeiyu/dafeiyu-crown.blend"
DEST = ROOT / "themes/agents/deepseek/figure/dafeiyu.glb"
WORK = ROOT / "build-review/rig3d"
RIBBON = ("Ahoge", "BlueBow", "Ribbon", "褶边发带", "BonnetSeam", "女仆发箍")
BASIN = ("Inverted basin", "Rolled lip", "Ring")
REFITTED = ("Mantle", "Fringe", "Temple")
TAIL = ("Whale tail", "Dorsal fluke", "Lower fluke", "Groove")


def parts(scene):
    classic, dining = sorted(scene.collection.children, key=lambda c: c.name)
    assert "WhaleFace" in classic.objects and "Inverted basin" in dining.objects
    for collection, offset in [(classic, .935), (dining, -.935)]:
        center = Matrix.Translation((offset, .092, 0))
        for src in collection.objects:
            name = src.name
            if name.startswith(REFITTED + RIBBON + BASIN):
                group = "Ribbon" if collection == classic else "Basin"
            elif name.startswith("WhaleFace"):
                if collection == classic:
                    continue
                group = ""
            elif collection == dining:
                continue
            else:
                group = "Tail" if name.startswith(TAIL) else ""
            yield src, group, center @ src.matrix_world


def budget(name):
    # Preserve the eye UVs, lace silhouette, and articulation of the long curls.
    for prefix, count in [
        ("WhaleFace", 6500), ("鲸纹", 2300), ("Whale bib", 980),
        (("Petticoat", "女仆衬裙", "女仆发箍", "Scalloped"), 950),
        (("Mantle", "褶边发带"), 650), ("Fringe", 790), ("Whale tail", 530),
        (("Coil", "Veil", "Temple"), 420), (("Tendril", "Piping"), 260),
        (("WhaleFin", "FinLace", "Ahoge", "BodyCore", "BonnetSeam",
          "ArmSkin", "袖管", "Dorsal", "Lower", "围裙褶边", "女仆扇贝"), 220),
        (("Button", "Bow knot", "Skirt bow", "Loop", "Hem ribbon", "Groove"), 40),
    ]:
        if name.startswith(prefix):
            return count
    return 104


def reduce_basin(mesh, name):
    # Keep complete radial loops on the spun steel. Irregular collapse creates
    # broken highlights even at very small sizes. The source has 112 spokes.
    step = 1 if name == "Inverted basin" else 2
    points = [v.co.copy() for v in mesh.vertices if (v.index // 112) % step == 0 and v.index % 2 == 0]
    faces = []
    for row in range(0, len(points) - 56, 56):
        for k in range(56):
            i, j = row + k, row + (k + 1) % 56
            faces.append((i, j, j + 56, i + 56))
    result = bpy.data.meshes.new(name)
    result.from_pydata(points, [], faces)
    result.update()
    if result.polygons[0].normal.dot(mesh.polygons[0].normal) < 0:
        result.flip_normals()
    return result


def simplify(scene):
    # Collect all source meshes before changing the dependency graph.
    deps = bpy.context.evaluated_depsgraph_get()
    copies = []
    for src, group, transform in parts(scene):
        mesh = bpy.data.meshes.new_from_object(src.evaluated_get(deps),
                                                preserve_all_data_layers=True, depsgraph=deps)
        mesh.transform(transform)
        if transform.to_3x3().determinant() < 0:
            mesh.flip_normals()
        if src.name.startswith(("WhaleFin", "FinLace", "BlueBow")):
            bm = bmesh.new()
            bm.from_mesh(mesh)
            bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-5)
            bm.to_mesh(mesh)
            bm.free()
        if src.name.startswith(BASIN):
            mesh = reduce_basin(mesh, src.name)
        copies.append((src.name, group, mesh))

    bpy.data.batch_remove(list(scene.objects))
    jobs = []
    for name, group, mesh in copies:
        obj = bpy.data.objects.new(name, mesh)
        scene.collection.objects.link(obj)
        if not name.startswith(BASIN):
            mod = obj.modifiers.new("Cursor", "DECIMATE")
            mod.ratio = min(1, budget(name) / len(mesh.loop_triangles))
            mod.use_collapse_triangulate = True
        jobs.append((obj, group))
    deps = bpy.context.evaluated_depsgraph_get()
    reduced = [bpy.data.meshes.new_from_object(o.evaluated_get(deps),
                preserve_all_data_layers=True, depsgraph=deps) for o, _ in jobs]
    for (obj, group), mesh in zip(jobs, reduced):
        obj.modifiers.clear()
        obj.data = mesh
        mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
        yield obj, group


def textures():
    images = {}
    for idx, width in [(0, 1536), (10, 384), (11, 1024)]:
        img = bpy.data.images[f"Image_{idx}"]
        if img.size[0] > width:
            img.scale(width, round(width * img.size[1] / img.size[0]))
            img.pack()
        images[idx] = img

    # The runtime reads UV0, not COLOR_0. Encode the original two-dimensional
    # indigo gradient in one bilinearly filtered LUT instead of flattening it.
    lut = bpy.data.images.new("Indigo", width=64, height=64, alpha=False)
    lut.colorspace_settings.name = "sRGB"
    lut.pixels[:] = [c for y in range(64) for x in range(64)
                     for c in (.58 * (x / 63)**2 + .017, (x / 63)**2 + .022, (y / 63)**2 + .04, 1)]
    lut.pack()
    images["tint"] = lut
    return images


def tint_uv(mesh):
    tint = mesh.color_attributes["Tint"].data
    uv = mesh.uv_layers.active or mesh.uv_layers.new()
    for loop, coord in zip(mesh.loops, uv.data):
        _, g, b, _ = tint[loop.vertex_index].color
        coord.uv = ((.5 + 63 * min(g, 1)**.5) / 64, (.5 + 63 * min(b, 1)**.5) / 64)


def original_color(obj):
    return obj.data.materials[0].node_tree.nodes["Principled BSDF"].inputs[0].default_value[:3]


def appearance(obj):
    name = obj.name
    if name.startswith("WhaleFace"):
        return "Face", 0
    if name.startswith(("鲸纹", "Whale bib")):
        return "Cloth Apron", 11
    if name.startswith("褶边发带"):
        return "Cloth Lace", 10
    if name.startswith("Fringe") and not name.startswith("Fringe | underside"):
        return "Hair Bangs", 0
    if name.startswith(("Mantle", "Temple", "Coil", "Veil", "Fringe", "Tendril")):
        tint_uv(obj.data)
        return "Hair Curls", "tint"
    if name.startswith(("Ahoge", "RibbonEnd")):
        return "Hair Tuft", (.056, .092, .315)
    if name.startswith(("BlueBow", "蓝宝石")):
        return "Cloth Azure", (.061, .259, .632)
    if name.startswith(("Ear", "ArmSkin", "LegSkin", "Hand", "Thumb", "Neck", "Foot")):
        return "Skin", (1, .756, .65)
    if name.startswith(("Pout", "Lip")):
        return "Face " + name, original_color(obj)
    if name.startswith(BASIN):
        steel = {"Inverted basin": (.202, .190, .212), "Rolled lip": (.395, .378, .412),
                  "Ring": (.218, .187, .198)}
        return "Metal " + name, steel[name]
    if name.startswith(TAIL):
        return "Cloth " + obj.data.materials[0].name, original_color(obj)
    if obj.data.materials[0].name in {"Brass", "Mat14", "Mat30", "Mat32", "Mat44", "Mat54", "Mat16"}:
        return "Metal Gold", (.77, .46, .17)
    if name.startswith(("FinLace", "ToeGlint")):
        return "Cloth Pearl", (.81, .824, 1)
    if name.startswith("CreamRubber"):
        return "Cloth Sole", (.46, .39, .35)
    if name.startswith(("女仆衬裙", "Petticoat", "袜", "左袜", "右袜", "Instep", "围裙褶边",
                        "女仆扇贝", "女仆发箍", "Scalloped", "Piping")):
        return "Cloth Cream", (.98, .856, .78)
    return "Cloth Navy", (.018, .024, .083)


def paint(obj, group, materials, images):
    label, color = appearance(obj)
    key = group + "|" + label if group else label
    if key not in materials:
        mat = bpy.data.materials.new(key)
        mat.use_nodes = True
        node = mat.node_tree.nodes.get("Principled BSDF")
        node.inputs["Metallic"].default_value = .85 if label.startswith("Metal") else 0
        if color in images:
            tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
            tex.image = images[color]
            tex.location = (-560, 290)
            mat.node_tree.links.new(tex.outputs["Color"], node.inputs["Base Color"])
        else:
            node.inputs["Base Color"].default_value = (*color, 1)
            mat.diffuse_color = (*color, 1)
        materials[key] = mat
    mesh = obj.data
    mesh.materials.clear()
    mesh.materials.append(materials[key])
    while mesh.color_attributes:
        mesh.color_attributes.remove(mesh.color_attributes[0])
    if mesh.uv_layers.active:
        mesh.uv_layers.active.name = "UVMap"


def binding(name, side):
    # (fixed joint, secondary joint, axis, transition start/end in bind space)
    if name.startswith(("WhaleFace", "BlinkLids", "Ear", "Pout", "Lip", "Fringe") + RIBBON[1:] + BASIN):
        return ("Head",)
    if name.startswith("Ahoge"):
        return ("Ahoge",)
    if name.startswith(("WhaleFin", "FinLace")):
        return ("Fin" + side,)
    if name.startswith(("Temple", "Tendril", "Coil", "Veil", "Mantle")):
        joint = "Hair.Back" if name.startswith("Mantle") else "Hair" + side
        return "Head", joint, 2, 1.13, .70
    if name.startswith(("ArmSkin", "袖管", "Wrist", "Hand", "Thumb", "女仆深蓝腕带", "腕", "女仆扇贝")):
        return ("Arm" + side,)
    if name.startswith(("Foot", "MaryJane", "SoleEdge", "CreamRubber", "Instep", "ShoeStrap",
                        "Buckle", "ToeGlint", "左袜", "右袜")):
        return ("Foot" + side,)
    if name.startswith(("袜筒", "LegSkin")):
        return "Leg" + side, "Foot" + side, 2, .17, .115
    if name.startswith("Whale tail"):
        return "Tail", "Fluke", 0, .38, .49
    if name.startswith(TAIL):
        return ("Fluke",)
    if name.startswith(("鲸纹", "Petticoat", "女仆衬裙", "Whale bib", "Scalloped", "Piping",
                        "Bow knot", "Skirt bow", "Loop", "Hem ribbon")):
        return "Body", "Skirt", 2, .66, .49
    return ("Body",)


def weight(obj):
    obj.vertex_groups.clear()
    side = ".L" if sum(p[0] for p in obj.bound_box) < 0 else ".R"
    joints = binding(obj.name, side)
    fixed = obj.vertex_groups.new(name=joints[0])
    if len(joints) == 1:
        fixed.add(list(range(len(obj.data.vertices))), 1, "REPLACE")
        return
    _, second, axis, start, end = joints
    moving = obj.vertex_groups.new(name=second)
    for v in obj.data.vertices:
        t = min(1, max(0, (v.co[axis] - start) / (end - start)))
        w = t*t*(3 - 2*t)
        if w < 1:
            fixed.add([v.index], 1 - w, "REPLACE")
        if w > 0:
            moving.add([v.index], w, "REPLACE")


def join(objects, name):
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    result = objects[0]
    bpy.context.view_layer.objects.active = result
    bpy.ops.object.join()
    result.name = name
    result.data.name = name
    return result


def package_glb(raw):
    # Blender can emit one texture per material even when the sampler and image
    # are identical. The runtime allocates a pixel buffer per texture entry.
    json_end = 20 + struct.unpack_from("<I", raw, 12)[0]
    doc = json.loads(raw[20:json_end])
    textures = []
    for mat in doc["materials"]:
        pbr = mat["pbrMetallicRoughness"]
        ref = pbr.get("baseColorTexture")
        if ref is not None:
            tex = doc["textures"][ref["index"]]
            if tex not in textures:
                textures.append(tex)
            ref["index"] = textures.index(tex)
    doc["textures"] = textures
    doc["asset"]["copyright"] = (
        "PekolandBBQ / Deepseek Dafeiyu v1.0.2, adapted by Animated Cursor. "
        "CC BY-NC-SA 4.0 https://creativecommons.org/licenses/by-nc-sa/4.0/ (see CREDITS.txt)"
    )
    blob = json.dumps(doc, separators=(",", ":")).encode()
    blob += b" " * (-len(blob) % 4)
    size = 20 + len(blob) + len(raw) - json_end
    header = struct.pack("<4sIII4s", b"glTF", 2, size, len(blob), b"JSON")
    return doc, header + blob + raw[json_end:]


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.open_mainfile(filepath=str(SOURCE), load_ui=False, use_scripts=False)
    scene = bpy.context.scene
    images = textures()
    groups, materials = {}, {}
    lids = []
    for obj, group in simplify(scene):
        paint(obj, group, materials, images)
        weight(obj)
        if obj.name.startswith("WhaleFace"):
            lids = prepare_face(obj)
        groups.setdefault(group or "Figure", []).append(obj)
    assert lids and set(groups) == {"Figure", "Ribbon", "Basin", "Tail"}
    for lid in lids:
        weight(lid)
    meshes = [join(objs, name) for name, objs in groups.items()]
    rig = create_rig()
    for obj in meshes + lids:
        obj.parent = rig
        obj.modifiers.new("Dafeiyu", "ARMATURE").object = rig
        assert all(g.name in rig.data.bones for g in obj.vertex_groups), [g.name for g in obj.vertex_groups]
    animate(rig)
    for lid in lids:
        animate_face(lid, CLIPS)
    scene.frame_set(0)
    bpy.data.orphans_purge(do_recursive=True)
    raw = WORK / "dafeiyu-export.glb"
    bpy.ops.export_scene.gltf(
        filepath=str(raw), export_format="GLB", export_animation_mode="NLA_TRACKS",
        export_frame_step=1, export_morph_normal=False, export_optimize_animation_keep_anim_armature=True,
    )
    doc, data = package_glb(raw.read_bytes())
    assert {a["name"] for a in doc["animations"]} == set(CLIPS)
    assert len(doc["skins"]) == 1
    for anim in doc["animations"]:
        paths = {c["target"]["path"] for c in anim["channels"]}
        assert "rotation" in paths and (anim["name"] not in {"Idle", "Click", "Sleep"} or "weights" in paths)
    DEST.write_bytes(data)
    print("Triangles", {obj.name: len(obj.data.loop_triangles) for obj in meshes + lids})
    print("Clips", {a["name"]: len(a["channels"]) for a in doc["animations"]})
    print(DEST, len(data), "bytes")
    # The editable file opens on the ribbon look and plays Idle on the timeline.
    for owner in [rig] + [lid.data.shape_keys for lid in lids]:
        track = owner.animation_data.nla_tracks["Idle"]
        track.mute = False
        owner.update_tag()
    scene.frame_set(0)
    bpy.data.objects["Basin"].hide_set(True)
    bpy.data.objects["Basin"].hide_render = True
    bpy.ops.wm.save_as_mainfile(filepath=str(WORK / "dafeiyu-rigged.blend"), compress=True)


if __name__ == "__main__":
    main()
