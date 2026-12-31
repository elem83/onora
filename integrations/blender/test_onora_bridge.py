import json
import shutil
import sys
from pathlib import Path

import bpy

script_dir = Path(__file__).resolve().parent
if str(script_dir) not in sys.path:
    sys.path.insert(0, str(script_dir))

import onora_bridge

root = Path.home() / ".cache" / "onora_bridge_test"
if root.exists():
    shutil.rmtree(root)
(root / ".onora").mkdir(parents=True, exist_ok=True)
(root / ".onora" / "project.json").write_text(json.dumps({"name": "bridge_test"}), encoding="utf-8")

ext_dir = root.parent / "onora_bridge_ext"
if ext_dir.exists():
    shutil.rmtree(ext_dir)
ext_dir.mkdir(parents=True, exist_ok=True)
albedo_src = ext_dir / "ext_albedo.png"
alpha_src = ext_dir / "ext_alpha.png"
img_a = bpy.data.images.new("ext_albedo", width=4, height=4, alpha=True)
img_a.filepath_raw = str(albedo_src)
img_a.file_format = "PNG"
img_a.save()
img_b = bpy.data.images.new("ext_alpha", width=4, height=4, alpha=True)
img_b.filepath_raw = str(alpha_src)
img_b.file_format = "PNG"
img_b.save()

bpy.ops.wm.read_factory_settings(use_empty=True)
onora_bridge.register()

scene = bpy.context.scene
props = scene.onora_bridge
props.project_dir = str(root)
props.target_collection = "test_room"
props.tags = "test,bridge"
props.export_scope = "SCENE"

bpy.ops.mesh.primitive_cube_add(location=(0.0, 0.0, 0.0))
lod0 = bpy.context.active_object
lod0.name = "Wall_LOD0"

bpy.ops.mesh.primitive_cube_add(location=(2.0, 0.0, 0.0))
lod1 = bpy.context.active_object
lod1.name = "Wall_LOD1"

bpy.ops.mesh.primitive_cube_add(location=(0.0, 0.0, 0.0))
col = bpy.context.active_object
col.name = "UCX_Wall"

bpy.ops.object.empty_add(location=(1.0, 2.0, 3.0))
sock = bpy.context.active_object
sock.name = "DoorSocket"

bpy.ops.object.light_add(type="POINT", location=(0.0, 1.0, 2.0))
lgt = bpy.context.active_object
lgt.name = "KeyLight"

bpy.ops.object.camera_add(location=(3.0, -3.0, 2.0))
cam = bpy.context.active_object
cam.name = "PreviewCam"

mat = bpy.data.materials.new("wall_mat")
mat.use_nodes = True
nt = mat.node_tree
bsdf = nt.nodes.get("Principled BSDF")
tex_col = nt.nodes.new("ShaderNodeTexImage")
tex_col.image = bpy.data.images.load(str(albedo_src))
nt.links.new(tex_col.outputs["Color"], bsdf.inputs["Base Color"])

tex_alpha = nt.nodes.new("ShaderNodeTexImage")
tex_alpha.image = bpy.data.images.load(str(alpha_src))
nt.links.new(tex_alpha.outputs["Color"], bsdf.inputs["Alpha"])

bsdf.inputs["Emission Color"].default_value = (0.2, 0.5, 0.8, 1.0)
bsdf.inputs["Emission Strength"].default_value = 1.5

lod0.data.materials.append(mat)
lod1.data.materials.append(mat)

res = bpy.ops.onora.publish()
assert "FINISHED" in res, f"publish failed: {res} ({props.last_status})"

glb = root / "assets" / "models" / "test_room" / "test_room.glb"
mat_json = root / "assets" / "materials" / "test_room" / "wall_mat.material.json"
prefab_json = root / "assets" / "models" / "test_room" / "test_room.prefab.json"
copied_tex = root / "assets" / "textures" / "wall_mat" / "ext_albedo.png"

assert glb.exists(), f"missing glb: {glb}"
assert mat_json.exists(), f"missing scoped material: {mat_json}"
assert prefab_json.exists(), f"missing prefab: {prefab_json}"
assert copied_tex.exists(), f"missing copied texture: {copied_tex}"

mat_data = json.loads(mat_json.read_text(encoding="utf-8"))
pins = {e["toPin"] for e in mat_data["graph"]["edges"] if e["toGuid"] == 0}
assert "BaseColor" in pins, f"missing BaseColor pin: {pins}"
assert "Opacity" in pins, f"missing Opacity pin: {pins}"
assert "EmissiveColor" in pins, f"missing EmissiveColor pin: {pins}"

prefab_data = json.loads(prefab_json.read_text(encoding="utf-8"))
assert len(prefab_data["colliders"]) == 1 and prefab_data["colliders"][0]["name"] == "UCX_Wall", prefab_data
assert [l["level"] for l in prefab_data["lods"]] == [0, 1], prefab_data
assert len(prefab_data["sockets"]) == 1 and prefab_data["sockets"][0]["name"] == "DoorSocket", prefab_data
assert len(prefab_data["lights"]) == 1 and prefab_data["lights"][0]["name"] == "KeyLight", prefab_data
assert len(prefab_data["cameras"]) == 1 and prefab_data["cameras"][0]["name"] == "PreviewCam", prefab_data

onora_bridge.unregister()
shutil.rmtree(root, ignore_errors=True)
shutil.rmtree(ext_dir, ignore_errors=True)
print("PASS onora_bridge headless test")
