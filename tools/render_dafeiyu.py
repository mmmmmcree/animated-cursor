"""Render the four fixed DeepSeek cursor choices with Blender 4.5 LTS.

blender -b --factory-startup --disable-autoexec --python-exit-code 1 -P tools/render_dafeiyu.py
"""
from pathlib import Path
from shutil import copyfile

import bpy

project = Path(__file__).resolve().parents[1]
source = project / "resources/models/dafeiyu/dafeiyu-crown.blend"
output = project / "themes/agents/deepseek/figure"
output.mkdir(parents=True, exist_ok=True)
copyfile(source.with_name("CREDITS.txt"), output / "CREDITS.txt")
bpy.ops.wm.open_mainfile(filepath=str(source), load_ui=False, use_scripts=False)
scene = bpy.context.scene
classic, dining = sorted(scene.collection.children, key=lambda group: group.name)
camera = scene.camera

# The reference scene composites a pair on a pale background. Keep its studio
# lights and materials, but isolate each collection on a transparent square.
scene.render.use_compositing = False
scene.render.film_transparent = True
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGBA"
scene.render.image_settings.color_depth = "8"
scene.render.resolution_percentage = 100
scene.render.resolution_x = scene.render.resolution_y = 640
scene.cycles.samples = 16
camera.data.ortho_scale = 2.20

# Keep the same framing and foot position regardless of accessory selection.
tail_parts = ("Whale tail", "Dorsal fluke", "Lower fluke", "Groove")
for group, name, center in ((classic, "ribbon", -0.935), (dining, "basin", 0.935)):
    classic.hide_render = group != classic
    dining.hide_render = group != dining
    camera.location.x = center
    tail = [obj for obj in group.objects if obj.name.startswith(tail_parts)]
    assert len(tail) == 15, "Check the whale tail and fin details in the source model"
    for suffix in ("", "-notail"):
        for obj in tail:
            obj.hide_render = bool(suffix)
        scene.render.filepath = str(output / (name + suffix + ".png"))
        bpy.ops.render.render(write_still=True)
