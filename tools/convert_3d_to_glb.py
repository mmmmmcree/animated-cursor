"""Reusable Blender CLI converter: .blend / .fbx / .glb / .vrm -> lightweight skinned .glb.

Supports both single-armature models (e.g. FISH2_toon_t002.blend) and hierarchical multi-skin
glTF characters with bone/empty-parented rigid parts (--unify-rig, e.g. PekolandBBQ chibi).

Usage:
    blender --background [input.blend] --python tools/convert_3d_to_glb.py -- \
        --input <path> --output <out.glb> [--preview <out.png>] \
        [--target-tris 16000] [--max-tex 1024] [--max-bones 64] \
        [--forward-axis auto|+X|-X|+Y|-Y] [--unify-rig]
"""

from __future__ import annotations

import argparse
import math
import os
import sys
import tempfile

import bpy
import mathutils


SKIP_NAME_TOKENS = (
    "outline",
    "描边",
    "proxy",
    "cage",
    "collider",
    "collision",
    "col_",
    "hitbox",
    "physics_cage",
)

UNIFY_SKIP_TOKENS = (
    "closedeyes",
    "smileblink",
    "pencil",
    "wateringcan",
    "openbook",
    "gamepad",
    "坐姿裙摆",
    "坐姿衬裙",
    "ink",
)

METALLIC_TOKENS = (
    "metal",
    "iron",
    "steel",
    "chrome",
    "basin",
    "盆",
)

KEEP_BONE_TOKENS = (
    "hips",
    "pelvis",
    "root",
    "spine",
    "chest",
    "neck",
    "head",
    "shoulder",
    "upper_arm",
    "upperarm",
    "forearm",
    "lower_arm",
    "lowerarm",
    "hand",
    "thigh",
    "upper_leg",
    "upperleg",
    "shin",
    "lower_leg",
    "lowerleg",
    "foot",
    "tail",
    "whale",
)

MERGE_FIRST_TOKENS = (
    "thumb",
    "index",
    "middle",
    "ring",
    "pinky",
    "little",
    "finger",
    "toe",
    "eye",
    "brow",
    "lid",
    "jaw",
    "mouth",
    "lip",
    "tongue",
    "ear",
    "cheek",
    "nose",
    "ribbon",
    "bow",
    "skirt",
    "dress",
    "apron",
    "frill",
    "lace",
    "hair",
)

# Anatomical remap for PekolandBBQ chibi rig (source ArmR/LegR are at +X = character Left when facing glTF +Z).
CHIBI_BONE_RENAME = {
    "Body": "hips",
    "ArmR": "upper_arm.L",
    "ElbowR": "forearm.L",
    "ArmL": "upper_arm.R",
    "ElbowL": "forearm.R",
    "LegR": "thigh.L",
    "KneeR": "shin.L",
    "LegL": "thigh.R",
    "KneeL": "shin.R",
    "WhaleTail": "tail_0",
    "TailBend": "tail_1",
}

CHIBI_NODE_TO_BONE = {
    "SideWavesR": "hair_L",
    "SideWavesL": "hair_R",
    "BackWaves": "hair_B",
    "Head": "head",
    "Flukes": "tail_1",
    "TailBend": "tail_1",
    "WhaleTail": "tail_0",
    "ElbowR": "forearm.L",
    "ElbowL": "forearm.R",
    "ArmR": "upper_arm.L",
    "ArmL": "upper_arm.R",
    "KneeR": "shin.L",
    "KneeL": "shin.R",
    "LegR": "thigh.L",
    "LegL": "thigh.R",
    "Body": "hips",
}


def parse_args() -> argparse.Namespace:
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1 :]
    else:
        argv = []
    parser = argparse.ArgumentParser(description="Convert 3D character asset to lightweight GLB.")
    parser.add_argument("--input", required=True, help="Source .blend, .fbx, .glb, or .vrm file")
    parser.add_argument("--output", required=True, help="Destination .glb path")
    parser.add_argument("--preview", default="", help="Optional 3-angle verification preview PNG")
    parser.add_argument("--target-tris", type=int, default=16000, help="Target total triangle budget")
    parser.add_argument("--max-tex", type=int, default=1024, help="Maximum primary texture size in pixels")
    parser.add_argument("--max-bones", type=int, default=64, help="Maximum deform bone count")
    parser.add_argument("--forward-axis", default="auto", choices=("auto", "+X", "-X", "+Y", "-Y"))
    parser.add_argument("--skip-outline-mats", action=argparse.BooleanOptionalAction, default=True)
    parser.add_argument("--unify-rig", action="store_true", help="Unify multi-skin/rigid-child glTF hierarchy")
    return parser.parse_args(argv)


def has_any(text: str, tokens: tuple[str, ...]) -> bool:
    low = text.lower()
    return any(tok in low for tok in tokens)


def is_non_color_map_name(name: str) -> bool:
    low = name.lower()
    if any(k in low for k in ("albedo", "basecolor", "base_color", "diffuse", "_rgb", "color")):
        return False
    return any(k in low for k in ("_normal", "_norm", "_rough", "_metal", "_bump", "_ao", "_spec", "normal", "roughness", "metallic"))


def load_source(input_path: str) -> None:
    ext = os.path.splitext(input_path)[1].lower()
    if ext == ".blend":
        cur = os.path.abspath(bpy.data.filepath) if bpy.data.filepath else ""
        if cur != os.path.abspath(input_path):
            bpy.ops.wm.open_mainfile(filepath=input_path)
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        if ext == ".fbx":
            bpy.ops.import_scene.fbx(filepath=input_path)
        elif ext in (".glb", ".gltf", ".vrm"):
            bpy.ops.import_scene.gltf(filepath=input_path)
        else:
            raise ValueError(f"Unsupported input extension: {ext}")


def resolve_missing_textures(input_path: str) -> None:
    has_missing = any(img.size[0] == 0 or img.size[1] == 0 for img in bpy.data.images if img.source == "FILE")
    if not has_missing:
        return
    base_dir = os.path.dirname(os.path.abspath(input_path))
    for candidate in (base_dir, os.path.dirname(base_dir)):
        try:
            bpy.ops.file.find_missing_files(directory=candidate)
        except Exception as exc:
            print(f"[WARN] find_missing_files({candidate}): {exc}")
    for img in bpy.data.images:
        if img.source == "FILE" and (img.size[0] == 0 or img.size[1] == 0):
            try:
                img.reload()
            except Exception as exc:
                print(f"[WARN] reload({img.name}): {exc}")


def ancestor_min_scale(obj: bpy.types.Object) -> float:
    sc_min = 1.0
    cur = obj
    while cur is not None:
        sc_min = min(sc_min, abs(cur.scale.x), abs(cur.scale.y), abs(cur.scale.z))
        cur = cur.parent
    return sc_min


def remove_helper_objects(unify_rig: bool) -> tuple[list[bpy.types.Object], bpy.types.Object | None]:
    bpy.context.view_layer.update()
    to_remove = []
    armature = None
    for obj in list(bpy.data.objects):
        if obj.type == "ARMATURE":
            if armature is None:
                armature = obj
            continue
        if obj.type == "EMPTY" and unify_rig:
            # Keep Empties briefly until unify_chibi_rig inspects them.
            continue
        if obj.type != "MESH":
            to_remove.append(obj)
            continue
        if obj.hide_render or obj.hide_viewport or has_any(obj.name, SKIP_NAME_TOKENS):
            to_remove.append(obj)
            continue
        if unify_rig and (ancestor_min_scale(obj) < 1e-3 or has_any(obj.name, UNIFY_SKIP_TOKENS)):
            to_remove.append(obj)
            continue
        if len(obj.data.polygons) == 0:
            to_remove.append(obj)

    for obj in to_remove:
        if obj.name in bpy.data.objects:
            bpy.data.objects.remove(obj, do_unlink=True)

    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    return meshes, armature


def unify_chibi_rig(meshes: list[bpy.types.Object], armature: bpy.types.Object | None) -> tuple[list[bpy.types.Object], bpy.types.Object]:
    """Unifies PekolandBBQ hierarchical Empty/bone-parented meshes into a clean 15-bone armature."""
    if armature is None:
        raise RuntimeError("--unify-rig requires an Armature in the source scene.")

    bpy.context.view_layer.update()

    # Clear actions first so bone/empty world positions reflect rest pose, EXCEPT keep already-evaluated head pos.
    def empty_world_pos(name: str, fallback: mathutils.Vector) -> mathutils.Vector:
        o = bpy.data.objects.get(name)
        return o.matrix_world.translation.copy() if o is not None else fallback

    head_pos = empty_world_pos("Head", mathutils.Vector((0.0, 0.0, 1.335)))
    hair_l_pos = empty_world_pos("SideWavesR", head_pos + mathutils.Vector((0.28, 0.0, 0.03)))
    hair_r_pos = empty_world_pos("SideWavesL", head_pos + mathutils.Vector((-0.28, 0.0, 0.03)))
    hair_b_pos = empty_world_pos("BackWaves", head_pos + mathutils.Vector((0.0, 0.16, 0.0)))

    # Map every mesh to its owning unified bone BEFORE removing Empties or mutating hierarchy.
    mesh_owner_bone: dict[str, str] = {}
    skinned_meshes: set[str] = set()
    for obj in meshes:
        has_arm_mod = any(m.type == "ARMATURE" for m in obj.modifiers) and len(obj.vertex_groups) > 0
        if has_arm_mod:
            skinned_meshes.add(obj.name)
            continue
        owner = "hips"
        cur = obj
        while cur is not None:
            if cur.name in CHIBI_NODE_TO_BONE:
                owner = CHIBI_NODE_TO_BONE[cur.name]
                break
            if cur.parent_type == "BONE" and cur.parent_bone:
                if cur.parent_bone in CHIBI_BONE_RENAME:
                    owner = CHIBI_BONE_RENAME[cur.parent_bone]
                    break
                if cur.parent_bone in CHIBI_NODE_TO_BONE:
                    owner = CHIBI_NODE_TO_BONE[cur.parent_bone]
                    break
            cur = cur.parent
        mesh_owner_bone[obj.name] = owner

    # Bake full world transform on rigid meshes BEFORE resetting armature pose/actions.
    for obj in meshes:
        if obj.name in skinned_meshes:
            continue
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        mw = obj.matrix_world.copy()
        obj.parent = None
        obj.matrix_world = mathutils.Matrix.Identity(4)
        obj.data.transform(mw)
        obj.data.update()

    # Clear actions and reset pose on armature.
    if armature.animation_data is not None:
        armature.animation_data.action = None
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)
    bpy.ops.object.select_all(action="DESELECT")
    armature.select_set(True)
    bpy.context.view_layer.objects.active = armature
    armature.data.pose_position = "REST"
    for pb in armature.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_euler = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
        pb.scale = (1.0, 1.0, 1.0)
    bpy.context.view_layer.update()

    # Rename existing bones to standard anatomical names & add head + 3 hair bones.
    bpy.ops.object.mode_set(mode="EDIT")
    ebones = armature.data.edit_bones
    for old_name, new_name in CHIBI_BONE_RENAME.items():
        if old_name in ebones:
            ebones[old_name].name = new_name

    # Ensure every bone connects smoothly with sensible tail direction and use_deform=True.
    arm_inv = armature.matrix_world.inverted()
    hips_eb = ebones.get("hips")
    if hips_eb is not None and "head" not in ebones:
        head_eb = ebones.new("head")
        head_eb.head = arm_inv @ head_pos
        head_eb.tail = head_eb.head + mathutils.Vector((0.0, 0.0, 0.35))
        head_eb.parent = hips_eb
        head_eb.use_deform = True

        for hname, hpos, htail_off in (
            ("hair_L", hair_l_pos, mathutils.Vector((0.0, 0.0, -0.30))),
            ("hair_R", hair_r_pos, mathutils.Vector((0.0, 0.0, -0.30))),
            ("hair_B", hair_b_pos, mathutils.Vector((0.0, 0.05, -0.32))),
        ):
            heb = ebones.new(hname)
            heb.head = arm_inv @ hpos
            heb.tail = heb.head + htail_off
            heb.parent = head_eb
            heb.use_deform = True

    for eb in ebones:
        eb.use_deform = True
        if (eb.tail - eb.head).length < 1e-4:
            eb.tail = eb.head + mathutils.Vector((0.0, 0.0, 0.08))
    bpy.ops.object.mode_set(mode="OBJECT")

    # Rename vertex groups on already-skinned meshes & attach rigid meshes to their owning bone.
    for obj in meshes:
        if obj.name in skinned_meshes:
            for vg in obj.vertex_groups:
                if vg.name in CHIBI_BONE_RENAME:
                    vg.name = CHIBI_BONE_RENAME[vg.name]
            for mod in list(obj.modifiers):
                if mod.type == "ARMATURE":
                    mod.object = armature
        else:
            for mod in list(obj.modifiers):
                obj.modifiers.remove(mod)
            obj.vertex_groups.clear()
            bone_name = mesh_owner_bone.get(obj.name, "hips")
            vg = obj.vertex_groups.new(name=bone_name)
            if len(obj.data.vertices) > 0:
                vg.add(list(range(len(obj.data.vertices))), 1.0, "REPLACE")
            obj.parent = armature
            obj.matrix_parent_inverse = mathutils.Matrix.Identity(4)
            mod = obj.modifiers.new(name="Armature", type="ARMATURE")
            mod.object = armature

    # Delete leftover Empties so export contains only clean Armature + Mesh nodes.
    for obj in [o for o in list(bpy.data.objects) if o.type == "EMPTY"]:
        bpy.data.objects.remove(obj, do_unlink=True)

    print(f"[UNIFY] Unified {len(meshes)} meshes ({len(skinned_meshes)} skinned, {len(meshes) - len(skinned_meshes)} rigid) onto {len(armature.data.bones)} bones")
    return meshes, armature


def strip_helper_modifiers_and_outline_slots(meshes: list[bpy.types.Object], skip_outline_mats: bool = True) -> None:
    for obj in meshes:
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        for mod in list(obj.modifiers):
            if mod.type != "ARMATURE":
                obj.modifiers.remove(mod)

        if not skip_outline_mats:
            continue
        outline_slots = [
            i for i, mat in enumerate(obj.data.materials)
            if mat is not None and has_any(mat.name, ("outline", "描边"))
        ]
        if not outline_slots:
            continue
        if any(p.material_index in outline_slots for p in obj.data.polygons):
            bpy.ops.object.select_all(action="DESELECT")
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            bpy.ops.object.mode_set(mode="EDIT")
            bpy.ops.mesh.select_all(action="DESELECT")
            bpy.ops.object.mode_set(mode="OBJECT")
            for p in obj.data.polygons:
                if p.material_index in outline_slots:
                    p.select = True
            bpy.ops.object.mode_set(mode="EDIT")
            bpy.ops.mesh.delete(type="FACE")
            bpy.ops.object.mode_set(mode="OBJECT")
        for idx in sorted(outline_slots, reverse=True):
            obj.data.materials.pop(index=idx)
        obj.data.validate(verbose=False, clean_customdata=False)


def trace_image(socket, visited=None) -> bpy.types.Image | None:
    if socket is None or not socket.is_linked:
        return None
    if visited is None:
        visited = set()
    node = socket.links[0].from_node
    if node in visited:
        return None
    visited.add(node)
    if node.type == "TEX_IMAGE" and node.image is not None and node.image.size[0] > 0:
        if not is_non_color_map_name(node.image.name):
            return node.image
    if node.type == "GROUP" and node.node_tree is not None:
        for gn in node.node_tree.nodes:
            if gn.type == "TEX_IMAGE" and gn.image is not None and gn.image.size[0] > 0:
                if not is_non_color_map_name(gn.image.name):
                    return gn.image
    for inp in node.inputs:
        if inp.is_linked:
            found = trace_image(inp, visited)
            if found is not None:
                return found
    return None


def find_primary_image_and_color(mat: bpy.types.Material) -> tuple[bpy.types.Image | None, tuple[float, float, float, float], bool]:
    fallback_col = (0.85, 0.85, 0.85, 1.0)
    alpha_mask = False
    if not mat.node_tree:
        dc = getattr(mat, "diffuse_color", fallback_col)
        return None, (dc[0], dc[1], dc[2], dc[3]), False

    nodes = mat.node_tree.nodes
    bsdf = next((n for n in nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is not None:
        bc_in = bsdf.inputs.get("Base Color")
        if bc_in is not None:
            if bc_in.is_linked:
                img = trace_image(bc_in)
                if img is not None:
                    if bsdf.inputs.get("Alpha") and bsdf.inputs["Alpha"].is_linked:
                        alpha_mask = True
                    return img, (1.0, 1.0, 1.0, 1.0), alpha_mask
            else:
                v = bc_in.default_value
                fallback_col = (v[0], v[1], v[2], v[3])

    candidates = []
    for n in nodes:
        if n.type == "TEX_IMAGE" and n.image is not None and n.image.size[0] > 0:
            if is_non_color_map_name(n.image.name):
                continue
            score = n.image.size[0] * n.image.size[1]
            if any(k in n.image.name.lower() for k in ("rgb", "color", "albedo", "base", "tex", "diffuse")):
                score *= 4
            candidates.append((score, n.image))
    if candidates:
        candidates.sort(key=lambda item: item[0], reverse=True)
        return candidates[0][1], (1.0, 1.0, 1.0, 1.0), alpha_mask

    return None, fallback_col, alpha_mask


def resize_and_pack_png(img: bpy.types.Image, max_tex: int, cache: dict[str, bpy.types.Image], tmp_dir: str) -> bpy.types.Image:
    key = f"{img.name}:{max_tex}"
    if key in cache:
        return cache[key]
    w, h = img.size[0], img.size[1]
    if w <= 0 or h <= 0:
        raise RuntimeError(f"Image '{img.name}' failed to load (size=0x0, filepath={img.filepath})")

    work = img.copy()
    work.name = f"glb_{img.name}"
    if max(w, h) > max_tex:
        scale = max_tex / float(max(w, h))
        nw = max(1, int(round(w * scale)))
        nh = max(1, int(round(h * scale)))
        work.scale(nw, nh)

    out_png = os.path.join(tmp_dir, f"tex_{len(cache)}.png")
    work.filepath_raw = out_png
    work.file_format = "PNG"
    work.save()

    packed = bpy.data.images.load(out_png, check_existing=False)
    packed.name = f"glb_tex_{len(cache)}.png"
    packed.colorspace_settings.name = "sRGB"
    packed.pack()
    bpy.data.images.remove(work)
    cache[key] = packed
    print(f"[TEX] {img.name} ({w}x{h}) -> {packed.size[0]}x{packed.size[1]} PNG packed ({os.path.getsize(out_png)} B)")
    return packed


def bake_vertex_color_gradients(meshes: list[bpy.types.Object], tmp_dir: str) -> set[str]:
    """Converts vertex-colored untextured meshes (e.g. chibi hair curls) into crisp vertical gradient PNG materials."""
    # Group untextured objects that carry vertex colors by (material_name, z_band_signature).
    baked_mats: set[str] = set()
    mat_objs: dict[str, list[bpy.types.Object]] = {}
    for obj in meshes:
        me = obj.data
        if not me.color_attributes or not me.materials:
            continue
        if me.uv_layers and any(m is not None and find_primary_image_and_color(m)[0] is not None for m in me.materials):
            continue
        mat = me.materials[0]
        if mat is None:
            continue
        raw_img, _, _ = find_primary_image_and_color(mat)
        if raw_img is not None:
            continue
        mat_objs.setdefault(mat.name, []).append(obj)

    for mat_name, objs in mat_objs.items():
        # Compute global Z range across all meshes using this vertex-colored material.
        zs = [p.z for o in objs for v in o.data.vertices for p in (o.matrix_world @ v.co,)]
        if not zs:
            continue
        z_min, z_max = min(zs), max(zs)
        z_span = max(1e-4, z_max - z_min)
        n_bands = 16
        sums = [[0.0, 0.0, 0.0, 0] for _ in range(n_bands)]

        for o in objs:
            me = o.data
            ca = me.color_attributes[0]
            # Assign clean UV layer mapped by normalized height (u=0.5, v=normalized Z).
            uv_layer = me.uv_layers[0] if me.uv_layers else me.uv_layers.new(name="UVMap")
            mw = o.matrix_world
            is_point = (ca.domain == "POINT")
            for poly in me.polygons:
                for li in poly.loop_indices:
                    vi = me.loops[li].vertex_index
                    vz = (mw @ me.vertices[vi].co).z
                    v_norm = max(0.0, min(1.0, (vz - z_min) / z_span))
                    uv_layer.data[li].uv = (0.5, v_norm)
                    col = ca.data[vi].color if is_point else ca.data[li].color
                    b = min(n_bands - 1, int(v_norm * n_bands))
                    sums[b][0] += col[0]
                    sums[b][1] += col[1]
                    sums[b][2] += col[2]
                    sums[b][3] += 1

        # Fill any empty band from nearest populated band.
        bands_rgb: list[tuple[float, float, float] | None] = [
            (s[0] / s[3], s[1] / s[3], s[2] / s[3]) if s[3] > 0 else None for s in sums
        ]
        valid_idx = [i for i, c in enumerate(bands_rgb) if c is not None]
        if not valid_idx:
            continue
        for i in range(n_bands):
            if bands_rgb[i] is None:
                nearest = min(valid_idx, key=lambda j: abs(j - i))
                bands_rgb[i] = bands_rgb[nearest]

        # Blender stores linear vertex colors; encode to sRGB bytes when creating non-float PNG image.
        def lin_to_srgb(x: float) -> float:
            x = max(0.0, min(1.0, x))
            return 12.92 * x if x <= 0.0031308 else 1.055 * (x ** (1.0 / 2.4)) - 0.055

        grad_img = bpy.data.images.new(f"vc_grad_{len(baked_mats)}", width=4, height=n_bands, alpha=False)
        pix = []
        for y in range(n_bands):
            r, g, b = bands_rgb[y]  # type: ignore[misc]
            sr, sg, sb = lin_to_srgb(r), lin_to_srgb(g), lin_to_srgb(b)
            for _ in range(4):
                pix.extend([sr, sg, sb, 1.0])
        grad_img.pixels[:] = pix
        out_png = os.path.join(tmp_dir, f"vc_grad_{len(baked_mats)}.png")
        grad_img.filepath_raw = out_png
        grad_img.file_format = "PNG"
        grad_img.save()
        bpy.data.images.remove(grad_img)

        packed = bpy.data.images.load(out_png, check_existing=False)
        packed.name = f"vc_grad_{len(baked_mats)}.png"
        packed.colorspace_settings.name = "sRGB"
        packed.pack()

        mat = bpy.data.materials[mat_name]
        if mat.node_tree is None:
            mat.use_nodes = True
        nt = mat.node_tree
        nt.nodes.clear()
        out_node = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        bsdf.inputs["Base Color"].default_value = (1.0, 1.0, 1.0, 1.0)
        bsdf.inputs["Metallic"].default_value = 0.0
        bsdf.inputs["Roughness"].default_value = 0.85
        tex_node = nt.nodes.new("ShaderNodeTexImage")
        tex_node.image = packed
        nt.links.new(tex_node.outputs["Color"], bsdf.inputs["Base Color"])
        nt.links.new(bsdf.outputs["BSDF"], out_node.inputs["Surface"])
        if hasattr(mat, "use_backface_culling"):
            mat.use_backface_culling = False
        baked_mats.add(mat_name)
        c_top = bands_rgb[-1]  # type: ignore[index]
        c_bot = bands_rgb[0]   # type: ignore[index]
        print(f"[VC-GRAD] {mat_name}: {len(objs)} objs -> bot=({c_bot[0]:.2f},{c_bot[1]:.2f},{c_bot[2]:.2f}) top=({c_top[0]:.2f},{c_top[1]:.2f},{c_top[2]:.2f})")
    return baked_mats


def simplify_materials(meshes: list[bpy.types.Object], max_tex: int, tmp_dir: str, unify_rig: bool = False) -> None:
    vc_baked_mats = bake_vertex_color_gradients(meshes, tmp_dir) if unify_rig else set()
    used_mats = set()
    for obj in meshes:
        for mat in obj.data.materials:
            if mat is not None:
                used_mats.add(mat)

    tex_cache: dict[str, bpy.types.Image] = {}
    for mat in used_mats:
        if mat.name in vc_baked_mats:
            continue
        raw_img, base_col, alpha_mask = find_primary_image_and_color(mat)
        # Keep face/apron crisp at max_tex, downscale secondary hair tiles on multi-texture chibi assets.
        eff_max = max_tex
        if unify_rig and raw_img is not None and max(raw_img.size[0], raw_img.size[1]) <= 1024:
            eff_max = min(max_tex, 512)
        packed_img = resize_and_pack_png(raw_img, eff_max, tex_cache, tmp_dir) if raw_img is not None else None
        is_metal = has_any(mat.name, METALLIC_TOKENS)

        if mat.node_tree is None:
            mat.use_nodes = True
        nt = mat.node_tree
        nt.nodes.clear()
        out_node = nt.nodes.new("ShaderNodeOutputMaterial")
        out_node.location = (300, 0)
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        bsdf.location = (0, 0)
        # Textured materials always use pure white baseColorFactor so emissive-coupled assets render brightly.
        bsdf.inputs["Base Color"].default_value = (1.0, 1.0, 1.0, 1.0) if packed_img is not None else base_col
        bsdf.inputs["Metallic"].default_value = 0.75 if is_metal else 0.0
        bsdf.inputs["Roughness"].default_value = 0.35 if is_metal else 0.85
        nt.links.new(bsdf.outputs["BSDF"], out_node.inputs["Surface"])

        if packed_img is not None:
            tex_node = nt.nodes.new("ShaderNodeTexImage")
            tex_node.location = (-320, 0)
            tex_node.image = packed_img
            nt.links.new(tex_node.outputs["Color"], bsdf.inputs["Base Color"])
            if alpha_mask:
                nt.links.new(tex_node.outputs["Alpha"], bsdf.inputs["Alpha"])
        if hasattr(mat, "use_backface_culling"):
            mat.use_backface_culling = False
        print(f"[MAT] {mat.name}: tex={packed_img.name if packed_img else None} metal={is_metal} alpha_mask={alpha_mask}")


def consolidate_bones(armature: bpy.types.Object | None, meshes: list[bpy.types.Object], max_bones: int) -> None:
    if armature is None:
        return
    armature.data.pose_position = "REST"
    def_bones = [b for b in armature.data.bones if b.use_deform]
    print(f"[RIG] Initial deform bones: {len(def_bones)} / budget {max_bones}")
    if len(def_bones) <= max_bones:
        return

    def merge_priority(b: bpy.types.Bone) -> tuple[int, int, str]:
        name_l = b.name.lower()
        depth = 0
        p = b.parent
        while p is not None:
            depth += 1
            p = p.parent
        if has_any(name_l, MERGE_FIRST_TOKENS):
            group = 0
        elif has_any(name_l, KEEP_BONE_TOKENS):
            group = 2
        else:
            group = 1
        return (group, -depth, b.name)

    def_set = {b.name for b in def_bones}
    candidates = sorted(def_bones, key=merge_priority)
    for b in candidates:
        if len(def_set) <= max_bones:
            break
        if b.parent is None:
            continue
        target = b.parent
        while target is not None and target.name not in def_set:
            target = target.parent
        if target is None:
            continue
        for obj in meshes:
            src_vg = obj.vertex_groups.get(b.name)
            if src_vg is None:
                continue
            dst_vg = obj.vertex_groups.get(target.name) or obj.vertex_groups.new(name=target.name)
            src_idx = src_vg.index
            for v in obj.data.vertices:
                for g in v.groups:
                    if g.group == src_idx and g.weight > 0.0:
                        dst_vg.add([v.index], g.weight, "ADD")
                        break
            obj.vertex_groups.remove(src_vg)
        b.use_deform = False
        def_set.remove(b.name)
        print(f"[RIG] Merged bone {b.name} -> {target.name}")
    print(f"[RIG] Final deform bones: {len(def_set)}")


def detect_forward_yaw_rotation(armature: bpy.types.Object | None, forward_axis: str) -> float:
    axis = forward_axis
    if axis == "auto" and armature is not None:
        toe_dx = toe_dy = 0.0
        n_feet = 0
        for b in armature.data.bones:
            nl = b.name.lower()
            if "foot" in nl:
                hd = armature.matrix_world @ b.head_local
                tl = armature.matrix_world @ b.tail_local
                toe_dx += (tl.x - hd.x)
                toe_dy += (tl.y - hd.y)
                n_feet += 1
        if n_feet > 0:
            if abs(toe_dx) >= abs(toe_dy):
                axis = "+X" if toe_dx > 0 else "-X"
            else:
                axis = "+Y" if toe_dy > 0 else "-Y"
    rot_map = {
        "-Y": 0.0,
        "+Y": math.pi,
        "+X": -math.pi * 0.5,
        "-X": math.pi * 0.5,
        "auto": 0.0,
    }
    print(f"[ORIENT] detected forward={axis}, applying Z rot={math.degrees(rot_map[axis]):.1f} deg")
    return rot_map[axis]


def normalize_orientation_and_scale(meshes: list[bpy.types.Object], armature: bpy.types.Object | None, forward_axis: str) -> None:
    if armature is not None:
        armature.data.pose_position = "REST"
        if armature.animation_data is not None:
            armature.animation_data.action = None
        for pb in armature.pose.bones:
            pb.location = (0.0, 0.0, 0.0)
            pb.rotation_euler = (0.0, 0.0, 0.0)
            pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
            pb.scale = (1.0, 1.0, 1.0)

    bpy.context.view_layer.update()
    yaw_z = detect_forward_yaw_rotation(armature, forward_axis)
    if abs(yaw_z) > 1e-4:
        bpy.ops.object.select_all(action="DESELECT")
        if armature is not None:
            armature.select_set(True)
            bpy.context.view_layer.objects.active = armature
            armature.rotation_euler.z += yaw_z
        else:
            for obj in meshes:
                obj.select_set(True)
                obj.rotation_euler.z += yaw_z
            bpy.context.view_layer.objects.active = meshes[0]
        bpy.context.view_layer.update()

    bpy.ops.object.select_all(action="DESELECT")
    if armature is not None:
        armature.select_set(True)
    for obj in meshes:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = armature if armature is not None else meshes[0]
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    bpy.context.view_layer.update()

    xs, ys, zs = [], [], []
    for obj in meshes:
        mw = obj.matrix_world
        for corner in obj.bound_box:
            p = mw @ mathutils.Vector(corner)
            xs.append(p.x); ys.append(p.y); zs.append(p.z)
    min_x, max_x = min(xs), max(xs)
    min_y, max_y = min(ys), max(ys)
    min_z, max_z = min(zs), max(zs)
    cx = 0.5 * (min_x + max_x)
    cy = 0.5 * (min_y + max_y)
    height = max(1e-4, max_z - min_z)
    inv_h = 1.0 / height

    shift = mathutils.Vector((-cx, -cy, -min_z))
    if armature is not None:
        armature.location += shift
        armature.scale *= inv_h
        armature.location *= inv_h
    else:
        for obj in meshes:
            obj.location += shift
            obj.scale *= inv_h
            obj.location *= inv_h
    bpy.context.view_layer.update()

    bpy.ops.object.select_all(action="DESELECT")
    if armature is not None:
        armature.select_set(True)
    for obj in meshes:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = armature if armature is not None else meshes[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.context.view_layer.update()

    zs2 = []
    for obj in meshes:
        for c in obj.bound_box:
            zs2.append((obj.matrix_world @ mathutils.Vector(c)).z)
    print(f"[NORM] height {height:.4f} -> {max(zs2) - min(zs2):.4f}, Z=[{min(zs2):.4f}..{max(zs2):.4f}]")


def decimate_and_limit_weights(meshes: list[bpy.types.Object], target_tris: int) -> None:
    def mesh_tris(obj: bpy.types.Object) -> int:
        return sum(max(1, len(p.vertices) - 2) for p in obj.data.polygons)

    total_before = sum(mesh_tris(o) for o in meshes)
    print(f"[MESH] Total triangles before decimation: {total_before} (target {target_tris})")

    if total_before > target_tris:
        weights = {}
        weighted_sum = 0.0
        for obj in meshes:
            t = mesh_tris(obj)
            nl = obj.name.lower()
            if "whaleface" in nl or ("face" in nl and "ink" not in nl) or "鲸纹围裙" in nl:
                prio = 3.2
            elif any(k in nl for k in ("backlayer", "sidemantle", "facecurl", "outerfork", "outerloop", "rearwave", "lowercurl", "ahoge")):
                prio = 1.35
            elif any(k in nl for k in ("body", "head")) and "band" not in nl:
                prio = 1.25
            elif any(k in nl for k in ("outfit", "dress", "cloth", "skirt", "围裙", "袖管")):
                prio = 1.20
            elif any(k in nl for k in ("headband", "bow", "ribbon", "花边", "发箍", "蕾丝")):
                prio = 0.65
            else:
                prio = 0.90
            weights[obj.name] = prio
            weighted_sum += t * prio
        base_ratio = target_tris / max(1.0, weighted_sum)

        for obj in meshes:
            t = mesh_tris(obj)
            if t < 160:
                continue
            ratio = max(0.035, min(1.0, base_ratio * weights[obj.name]))
            if ratio >= 0.98:
                continue
            bpy.ops.object.select_all(action="DESELECT")
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            if obj.data.shape_keys is not None:
                obj.shape_key_clear()
            dec = obj.modifiers.new(name="GLB_Decimate", type="DECIMATE")
            dec.decimate_type = "COLLAPSE"
            dec.ratio = ratio
            dec.use_collapse_triangulate = True
            bpy.ops.object.modifier_move_to_index(modifier=dec.name, index=0)
            bpy.ops.object.modifier_apply(modifier=dec.name)
            obj.data.validate(verbose=False, clean_customdata=False)
            if t >= 1500:
                print(f"[DEC] {obj.name}: {t} -> {mesh_tris(obj)} tris (ratio={ratio:.3f})")

    total_after = sum(mesh_tris(o) for o in meshes)
    print(f"[MESH] Total triangles after decimation: {total_after}")

    for obj in meshes:
        if len(obj.vertex_groups) == 0:
            continue
        bpy.ops.object.select_all(action="DESELECT")
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        try:
            bpy.ops.object.vertex_group_limit_total(group_select_mode="ALL", limit=4)
            bpy.ops.object.vertex_group_normalize_all(group_select_mode="ALL", lock_active=False)
        except Exception as exc:
            print(f"[WARN] Weight limit/normalize on {obj.name}: {exc}")


def join_meshes_if_requested(meshes: list[bpy.types.Object], armature: bpy.types.Object | None) -> list[bpy.types.Object]:
    """Joins many tiny rigid/skinned parts into a single multi-material skinned mesh for low draw calls."""
    if len(meshes) <= 12:
        return meshes
    bpy.ops.object.select_all(action="DESELECT")
    for obj in meshes:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    joined = bpy.context.view_layer.objects.active
    joined.name = "CharacterMesh"
    if armature is not None:
        for mod in list(joined.modifiers):
            if mod.type == "ARMATURE":
                mod.object = armature
    print(f"[JOIN] Joined {len(meshes)} meshes -> 1 object ({len(joined.data.materials)} material slots)")
    return [joined]


def export_glb(output_path: str) -> None:
    os.makedirs(os.path.dirname(os.path.abspath(output_path)), exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=output_path,
        export_format="GLB",
        export_yup=True,
        export_apply=False,
        export_texcoords=True,
        export_normals=True,
        export_tangents=False,
        export_materials="EXPORT",
        export_skins=True,
        export_def_bones=True,
        export_animations=False,
        export_image_format="AUTO",
    )
    size = os.path.getsize(output_path)
    with open(output_path, "rb") as f:
        magic = f.read(4)
    if magic != b"glTF":
        raise RuntimeError(f"Exported file does not have glTF magic: {magic!r}")
    print(f"[EXPORT] Wrote {output_path} ({size / (1024 * 1024):.2f} MB, magic={magic.decode('ascii')})")


def render_verification_preview(glb_path: str, preview_path: str) -> None:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=glb_path)
    bpy.context.view_layer.update()
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "FLAT"
    scene.display.shading.color_type = "TEXTURE"
    scene.render.image_settings.file_format = "PNG"
    scene.render.resolution_x = 512
    scene.render.resolution_y = 512
    scene.render.film_transparent = False
    scene.display.shading.background_type = "VIEWPORT"
    scene.display.shading.background_color = (0.80, 0.82, 0.86)

    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    xs, ys, zs = [], [], []
    for o in meshes:
        mw = o.matrix_world
        for v in o.data.vertices:
            p = mw @ v.co
            xs.append(p.x); ys.append(p.y); zs.append(p.z)
    mn_x, mx_x = min(xs), max(xs)
    mn_y, mx_y = min(ys), max(ys)
    mn_z, mx_z = min(zs), max(zs)
    print(f"[REIMPORT-BOUNDS] X=[{mn_x:.3f}..{mx_x:.3f}] Y=[{mn_y:.3f}..{mx_y:.3f}] Z=[{mn_z:.3f}..{mx_z:.3f}]")
    center = mathutils.Vector((0.5 * (mn_x + mx_x), 0.5 * (mn_y + mx_y), 0.5 * (mn_z + mx_z)))
    span = max(0.5, max(mx_x - mn_x, mx_y - mn_y, mx_z - mn_z))

    cam_data = bpy.data.cameras.new("PrevCam")
    cam_data.type = "ORTHO"
    cam_data.sensor_fit = "VERTICAL"
    cam_data.ortho_scale = span * 1.15
    cam = bpy.data.objects.new("PrevCam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    angles = [("front", 0.0), ("3q", math.radians(38.0)), ("back", math.pi)]
    tiles = []
    with tempfile.TemporaryDirectory() as td:
        for label, yaw in angles:
            dist = 2.5
            cam.location = (
                center.x + math.sin(yaw) * dist,
                center.y - math.cos(yaw) * dist,
                center.z + 0.02,
            )
            direction = center - cam.location
            cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
            out_tile = os.path.join(td, f"{label}.png")
            scene.render.filepath = out_tile
            bpy.ops.render.render(write_still=True)
            img = bpy.data.images.load(out_tile)
            tiles.append((list(img.pixels[:]), img.size[0], img.size[1]))
            bpy.data.images.remove(img)

        tw, th = tiles[0][1], tiles[0][2]
        sheet = bpy.data.images.new("PreviewSheet", width=tw * 3, height=th, alpha=True)
        buf = [0.0] * (tw * 3 * th * 4)
        for ti, (pix, w, h) in enumerate(tiles):
            for y in range(h):
                src_off = y * w * 4
                dst_off = (y * tw * 3 + ti * tw) * 4
                buf[dst_off : dst_off + w * 4] = pix[src_off : src_off + w * 4]
        sheet.pixels[:] = buf
        os.makedirs(os.path.dirname(os.path.abspath(preview_path)), exist_ok=True)
        sheet.filepath_raw = preview_path
        sheet.file_format = "PNG"
        sheet.save()
        bpy.data.images.remove(sheet)
    print(f"[PREVIEW] Saved 3-angle verification sheet to {preview_path}")


def main() -> None:
    args = parse_args()
    load_source(args.input)
    resolve_missing_textures(args.input)
    meshes, armature = remove_helper_objects(args.unify_rig)
    if not meshes:
        raise RuntimeError("No visible character meshes found in input asset.")
    if args.unify_rig:
        meshes, armature = unify_chibi_rig(meshes, armature)
    strip_helper_modifiers_and_outline_slots(meshes, args.skip_outline_mats)
    with tempfile.TemporaryDirectory() as tmp_dir:
        simplify_materials(meshes, args.max_tex, tmp_dir, args.unify_rig)
        consolidate_bones(armature, meshes, args.max_bones)
        normalize_orientation_and_scale(meshes, armature, args.forward_axis)
        decimate_and_limit_weights(meshes, args.target_tris)
        if args.unify_rig:
            meshes = join_meshes_if_requested(meshes, armature)
        export_glb(args.output)
    if args.preview:
        render_verification_preview(args.output, args.preview)


if __name__ == "__main__":
    main()
