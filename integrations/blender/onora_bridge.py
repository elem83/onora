bl_info = {
    "name": "Onora Bridge",
    "author": "Onora",
    "version": (0, 3, 0),
    "blender": (3, 6, 0),
    "location": "View3D > Sidebar > Onora",
    "description": "Non-blocking Live Sync, Publish, and Library Browser bridge for Onora projects",
    "category": "Import-Export",
}

import hashlib
import json
import math
import os
import re
import shutil
import socket
import subprocess
import threading
from pathlib import Path

import bpy
from bpy.app.handlers import persistent


SUPPORTED_NODES = {
    "OUTPUT_MATERIAL",
    "BSDF_PRINCIPLED",
    "TEX_IMAGE",
    "TEX_COORD",
    "MAPPING",
    "NORMAL_MAP",
    "VALTORGB",
    "MATH",
    "MIX",
    "MIX_RGB",
    "EMISSION",
    "REROUTE",
}


def daemon_socket_path(project_root):
    onora_home = os.environ.get("ONORA_HOME", "").strip()
    if onora_home:
        runtime_dir = Path(onora_home) / "runtime"
    else:
        xdg_runtime = os.environ.get("XDG_RUNTIME_DIR", "").strip()
        if xdg_runtime:
            runtime_dir = Path(xdg_runtime) / "onora"
        else:
            xdg_state = os.environ.get("XDG_STATE_HOME", "").strip()
            base = Path(xdg_state) if xdg_state else Path.home() / ".local" / "state"
            runtime_dir = base / "run" / "onora"
    digest = hashlib.sha256(str(project_root).encode("utf-8")).hexdigest()[:16]
    return runtime_dir / f"{digest}.sock"


def send_daemon_request(project_root, cmd, args=None, timeout=1.5):
    sock_path = daemon_socket_path(project_root)
    if not sock_path.exists():
        return None
    try:
        client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        client.settimeout(timeout)
        client.connect(str(sock_path))
        payload = json.dumps({"cmd": cmd, "args": args}) + "\n"
        client.sendall(payload.encode("utf-8"))
        chunks = []
        while True:
            data = client.recv(8192)
            if not data:
                break
            chunks.append(data)
            if b"\n" in data:
                break
        client.close()
        raw = b"".join(chunks).decode("utf-8").strip()
        return json.loads(raw) if raw else None
    except Exception:
        return None


def notify_project_async(project_root, onora_bin):
    def worker():
        resp = send_daemon_request(project_root, "scan", None, timeout=4.0)
        if resp and resp.get("ok"):
            return
        cmd = [onora_bin or "onora", "assets", "scan", "--project", str(project_root), "--json"]
        try:
            subprocess.run(cmd, check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20)
        except Exception:
            pass

    thread = threading.Thread(target=worker, daemon=True)
    thread.start()


def to_onora_vec3(v):
    return [round(float(v[0]), 4), round(float(v[2]), 4), round(float(-v[1]), 4)]


def to_onora_rot_deg(obj):
    euler = obj.rotation_euler
    return [
        round(math.degrees(float(euler.x)), 3),
        round(math.degrees(float(euler.z)), 3),
        round(math.degrees(float(-euler.y)), 3),
    ]


def to_onora_scale(obj):
    s = obj.scale
    return [round(float(s.x), 4), round(float(s.z), 4), round(float(s.y), 4)]


def materialize_image_to_project(img, mat_name, project_root):
    if not img:
        return None
    tex_dir = project_root / "assets" / "textures" / mat_name
    tex_dir.mkdir(parents=True, exist_ok=True)
    if img.packed_file is not None:
        ext = ".png"
        safe_stem = Path(img.name).stem.lower().replace(" ", "_") or "packed"
        dst = tex_dir / f"{safe_stem}{ext}"
        img.filepath_raw = str(dst)
        img.file_format = "PNG"
        img.save()
        return str(dst.relative_to(project_root))

    raw_path = bpy.path.abspath(img.filepath)
    if not raw_path:
        return None
    src = Path(raw_path).resolve()
    if not src.exists():
        return None
    try:
        return str(src.relative_to(project_root))
    except Exception:
        dst = tex_dir / src.name
        if not dst.exists() or dst.stat().st_size != src.stat().st_size:
            shutil.copy2(src, dst)
        return str(dst.relative_to(project_root))


def export_onora_material(mat, project_root, scope_stem):
    if not mat or not mat.use_nodes or not mat.node_tree:
        return None
    principled = None
    for node in mat.node_tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            principled = node
            break
    if principled is None:
        return None

    safe_name = mat.name.lower().replace(" ", "_")
    nodes = []
    edges = []
    next_guid = 1
    y = 40

    def linked_image(socket_name):
        sock = principled.inputs.get(socket_name)
        if not sock or not sock.is_linked:
            return None
        from_node = sock.links[0].from_node
        if from_node.type == "NORMAL_MAP" and from_node.inputs.get("Color") and from_node.inputs["Color"].is_linked:
            from_node = from_node.inputs["Color"].links[0].from_node
        if from_node.type == "TEX_IMAGE" and from_node.image:
            return materialize_image_to_project(from_node.image, safe_name, project_root)
        return None

    base_tex = linked_image("Base Color")
    if base_tex:
        g = next_guid
        next_guid += 1
        nodes.append({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Base Color Map",
            "parameter": "base_color_map",
            "group": "Surface",
            "texture": base_tex,
            "srgb": True,
            "x": 40,
            "y": y,
        })
        edges.append({"fromGuid": g, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor"})
        y += 180
    else:
        col = principled.inputs.get("Base Color")
        rgb = [round(float(c), 4) for c in col.default_value[:4]] if col else [0.55, 0.55, 0.55, 1.0]
        g = next_guid
        next_guid += 1
        nodes.append({
            "guid": g,
            "type": "VectorParameter",
            "name": "Base Color",
            "parameter": "base_color",
            "group": "Surface",
            "x": 40,
            "y": y,
            "values": rgb,
        })
        edges.append({"fromGuid": g, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor"})
        y += 160

    for socket_name, param, to_pin in (
        ("Roughness", "roughness", "Roughness"),
        ("Metallic", "metallic", "Metallic"),
    ):
        tex = linked_image(socket_name)
        if tex:
            g = next_guid
            next_guid += 1
            nodes.append({
                "guid": g,
                "type": "TextureSampleParameter2D",
                "name": f"{socket_name} Map",
                "parameter": f"{param}_map",
                "group": "Surface",
                "texture": tex,
                "srgb": False,
                "x": 40,
                "y": y,
            })
            edges.append({"fromGuid": g, "fromPin": "R", "toGuid": 0, "toPin": to_pin})
            y += 180
        else:
            sock = principled.inputs.get(socket_name)
            val = round(float(sock.default_value), 4) if sock else (0.5 if param == "roughness" else 0.0)
            g = next_guid
            next_guid += 1
            nodes.append({
                "guid": g,
                "type": "ScalarParameter",
                "name": socket_name,
                "parameter": param,
                "group": "Surface",
                "hasRange": True,
                "minValue": 0.0,
                "maxValue": 1.0,
                "x": 40,
                "y": y,
                "values": [val],
            })
            edges.append({"fromGuid": g, "fromPin": "Value", "toGuid": 0, "toPin": to_pin})
            y += 120

    normal_tex = linked_image("Normal")
    if normal_tex:
        tex_g = next_guid
        two_g = next_guid + 1
        mul_g = next_guid + 2
        one_g = next_guid + 3
        sub_g = next_guid + 4
        next_guid += 5
        nodes.extend([
            {
                "guid": tex_g,
                "type": "TextureSampleParameter2D",
                "name": "Normal Map",
                "parameter": "normal_map",
                "group": "Surface",
                "texture": normal_tex,
                "srgb": False,
                "x": 40,
                "y": y,
            },
            {"guid": two_g, "type": "Constant", "name": "Two", "x": 260, "y": y - 40, "values": [2.0]},
            {"guid": mul_g, "type": "Multiply", "name": "NormScale", "x": 380, "y": y},
            {"guid": one_g, "type": "Constant", "name": "One", "x": 460, "y": y - 40, "values": [1.0]},
            {"guid": sub_g, "type": "Subtract", "name": "NormUnpack", "x": 580, "y": y},
        ])
        edges.extend([
            {"fromGuid": tex_g, "fromPin": "RGB", "toGuid": mul_g, "toPin": "A"},
            {"fromGuid": two_g, "fromPin": "Value", "toGuid": mul_g, "toPin": "B"},
            {"fromGuid": mul_g, "fromPin": "Out", "toGuid": sub_g, "toPin": "A"},
            {"fromGuid": one_g, "fromPin": "Value", "toGuid": sub_g, "toPin": "B"},
            {"fromGuid": sub_g, "fromPin": "Out", "toGuid": 0, "toPin": "Normal"},
        ])

    alpha_tex = linked_image("Alpha")
    if alpha_tex:
        g = next_guid
        next_guid += 1
        nodes.append({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Alpha Map",
            "parameter": "alpha_map",
            "group": "Surface",
            "texture": alpha_tex,
            "srgb": False,
            "x": 40,
            "y": y,
        })
        edges.append({"fromGuid": g, "fromPin": "R", "toGuid": 0, "toPin": "Opacity"})
        y += 180

    emission_tex = linked_image("Emission Color")
    if emission_tex:
        g = next_guid
        next_guid += 1
        nodes.append({
            "guid": g,
            "type": "TextureSampleParameter2D",
            "name": "Emission Map",
            "parameter": "emission_map",
            "group": "Surface",
            "texture": emission_tex,
            "srgb": True,
            "x": 40,
            "y": y,
        })
        edges.append({"fromGuid": g, "fromPin": "RGB", "toGuid": 0, "toPin": "EmissiveColor"})
        y += 180
    else:
        em_col_sock = principled.inputs.get("Emission Color")
        em_str_sock = principled.inputs.get("Emission Strength")
        em_str = float(em_str_sock.default_value) if em_str_sock else 0.0
        if em_col_sock and em_str > 0.0001:
            c = em_col_sock.default_value
            if c[0] > 0.0001 or c[1] > 0.0001 or c[2] > 0.0001:
                g = next_guid
                next_guid += 1
                nodes.append({
                    "guid": g,
                    "type": "VectorParameter",
                    "name": "Emissive Color",
                    "parameter": "emissive_color",
                    "group": "Surface",
                    "values": [
                        round(float(c[0]) * em_str, 4),
                        round(float(c[1]) * em_str, 4),
                        round(float(c[2]) * em_str, 4),
                    ],
                    "x": 40,
                    "y": y,
                })
                edges.append({"fromGuid": g, "fromPin": "RGB", "toGuid": 0, "toPin": "EmissiveColor"})
                y += 140

    alpha_sock = principled.inputs.get("Alpha")
    alpha_val = float(alpha_sock.default_value) if alpha_sock else 1.0
    blend_mode = "translucent" if (alpha_sock and alpha_sock.is_linked) or alpha_val < 0.999 else "opaque"
    two_sided = not bool(getattr(mat, "use_backface_culling", True))

    mat_dir = project_root / "assets" / "materials" / scope_stem
    mat_dir.mkdir(parents=True, exist_ok=True)
    out_path = mat_dir / f"{safe_name}.material.json"
    doc = {
        "name": safe_name,
        "graph": {
            "version": 2,
            "props": {
                "blendMode": blend_mode,
                "shadingModel": "default_lit",
                "twoSided": two_sided,
            },
            "nodes": nodes,
            "edges": edges,
        },
    }
    out_path.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
    return out_path


def validate_materials_for_export(objects):
    warnings = []
    seen = set()
    for obj in objects:
        if obj.type != "MESH" or not obj.data:
            continue
        for slot in obj.material_slots:
            mat = slot.material
            if not mat or mat.name in seen:
                continue
            seen.add(mat.name)
            if not mat.use_nodes or not mat.node_tree:
                continue
            for node in mat.node_tree.nodes:
                if node.type not in SUPPORTED_NODES:
                    warnings.append(
                        f"Material '{mat.name}' uses unsupported node '{node.name}' ({node.type})."
                    )
    return warnings


_last_daemon_seq = 0


def is_collider_mesh(obj):
    upper = obj.name.upper()
    return upper.startswith("UCX_") or upper.startswith("COL_") or upper.startswith("COLLISION_")


def lod_level_for_mesh(obj):
    match = re.search(r"_LOD(\d+)$", obj.name, re.IGNORECASE)
    if match:
        return int(match.group(1))
    return None


def build_manifest(objects, collection_name, tags):
    sockets = []
    lights = []
    cameras = []
    colliders = []
    lods = []
    for obj in objects:
        entry_base = {
            "name": obj.name,
            "position": to_onora_vec3(obj.location),
            "rotationDeg": to_onora_rot_deg(obj),
            "scale": to_onora_scale(obj),
        }
        if obj.type == "EMPTY":
            sockets.append(entry_base)
        elif obj.type == "LIGHT":
            light_entry = dict(entry_base)
            light_entry["energy"] = round(float(obj.data.energy), 4)
            light_entry["color"] = [round(float(c), 4) for c in obj.data.color]
            light_entry["radius"] = round(float(getattr(obj.data, "shadow_soft_size", 10.0)), 4)
            lights.append(light_entry)
        elif obj.type == "CAMERA":
            cameras.append(entry_base)
        elif obj.type == "MESH":
            if is_collider_mesh(obj):
                col_entry = dict(entry_base)
                col_entry["kind"] = "convex"
                colliders.append(col_entry)
            else:
                lod = lod_level_for_mesh(obj)
                if lod is not None:
                    lod_entry = dict(entry_base)
                    lod_entry["level"] = lod
                    lods.append(lod_entry)
    lods.sort(key=lambda item: item["level"])
    return {
        "collection": collection_name,
        "tags": [t.strip() for t in tags.split(",") if t.strip()],
        "sockets": sockets,
        "lights": lights,
        "cameras": cameras,
        "colliders": colliders,
        "lods": lods,
    }


def resolve_export_objects(context):
    props = context.scene.onora_bridge
    if props.export_scope == "SELECTED":
        return list(context.selected_objects)
    if props.export_scope == "COLLECTION":
        col = bpy.data.collections.get(props.target_collection)
        if col is not None:
            return list(col.all_objects)
    return list(context.scene.objects)


def export_to_project(context, publish=False):
    props = context.scene.onora_bridge
    project_root = Path(bpy.path.abspath(props.project_dir)).resolve()
    manifest_file = project_root / ".onora" / "project.json"
    if not manifest_file.exists():
        return False, f"No .onora/project.json found in {project_root}"

    target_collection = props.target_collection or context.scene.name
    stem = target_collection.lower().replace(" ", "_")
    if publish:
        out_dir = project_root / "assets" / "models" / stem
    else:
        out_dir = project_root / "assets" / "models" / "_live" / stem
    out_dir.mkdir(parents=True, exist_ok=True)

    target_objects = resolve_export_objects(context)
    mesh_objects = [o for o in target_objects if o.type == "MESH"]
    if not mesh_objects:
        return False, "No mesh objects found for current export scope."

    node_warnings = validate_materials_for_export(mesh_objects)
    glb_path = out_dir / f"{stem}.glb"

    prev_selected = list(context.selected_objects)
    prev_active = context.view_layer.objects.active
    for obj in context.scene.objects:
        obj.select_set(False)
    for obj in mesh_objects:
        obj.select_set(True)
    context.view_layer.objects.active = mesh_objects[0]
    try:
        bpy.ops.export_scene.gltf(
            filepath=str(glb_path),
            export_format="GLB",
            use_selection=True,
            export_apply=True,
            export_yup=True,
        )
    finally:
        for obj in context.scene.objects:
            obj.select_set(False)
        for obj in prev_selected:
            if obj.name in context.scene.objects:
                obj.select_set(True)
        context.view_layer.objects.active = prev_active

    exported_mats = []
    seen_mats = set()
    for obj in mesh_objects:
        if is_collider_mesh(obj):
            continue
        for slot in obj.material_slots:
            if slot.material and slot.material.name not in seen_mats:
                seen_mats.add(slot.material.name)
                mat_file = export_onora_material(slot.material, project_root, stem)
                if mat_file is not None:
                    exported_mats.append(str(mat_file.relative_to(project_root)))

    if publish:
        manifest_data = build_manifest(target_objects, target_collection, props.tags)
        manifest_data["asset"] = str(glb_path.relative_to(project_root))
        manifest_data["materials"] = exported_mats
        (out_dir / f"{stem}.prefab.json").write_text(json.dumps(manifest_data, indent=2) + "\n", encoding="utf-8")

    notify_project_async(project_root, props.onora_binary)

    if node_warnings:
        return True, f"Exported {glb_path.name} ({len(exported_mats)} mat, {len(node_warnings)} warn)"
    return True, f"Exported {glb_path.relative_to(project_root)} ({len(exported_mats)} mat)"


@persistent
def on_save_post(_dummy):
    scene = bpy.context.scene
    if not scene or not hasattr(scene, "onora_bridge"):
        return
    if scene.onora_bridge.live_sync:
        ok, msg = export_to_project(bpy.context, publish=False)
        scene.onora_bridge.last_status = msg if ok else f"ERR: {msg}"


class OnoraLibraryItem(bpy.types.PropertyGroup):
    guid: bpy.props.StringProperty(name="GUID", default="")
    name: bpy.props.StringProperty(name="Name", default="")
    path: bpy.props.StringProperty(name="Path", default="")
    asset_type: bpy.props.StringProperty(name="Type", default="")
    collection: bpy.props.StringProperty(name="Collection", default="")
    status: bpy.props.StringProperty(name="Status", default="")


class OnoraBridgeProps(bpy.types.PropertyGroup):
    project_dir: bpy.props.StringProperty(name="Project Dir", subtype="DIR_PATH", default="")
    target_collection: bpy.props.StringProperty(name="Collection", default="room")
    tags: bpy.props.StringProperty(name="Tags", default="blender")
    onora_binary: bpy.props.StringProperty(name="Onora CLI", default="onora")
    export_scope: bpy.props.EnumProperty(
        name="Scope",
        items=[
            ("SCENE", "Scene", "Export all objects in the scene"),
            ("COLLECTION", "Collection", "Export objects in Target Collection"),
            ("SELECTED", "Selected", "Export currently selected objects"),
        ],
        default="SCENE",
    )
    library_search: bpy.props.StringProperty(name="Search", default="")
    live_sync: bpy.props.BoolProperty(name="Live Sync on Save", default=False)
    last_status: bpy.props.StringProperty(name="Status", default="Idle")
    library_items: bpy.props.CollectionProperty(type=OnoraLibraryItem)


class ONORA_OT_export_live(bpy.types.Operator):
    bl_idname = "onora.export_live"
    bl_label = "Sync Now"

    def execute(self, context):
        ok, msg = export_to_project(context, publish=False)
        context.scene.onora_bridge.last_status = msg
        self.report({"INFO"} if ok else {"ERROR"}, msg)
        return {"FINISHED"} if ok else {"CANCELLED"}


class ONORA_OT_publish(bpy.types.Operator):
    bl_idname = "onora.publish"
    bl_label = "Publish Prefab"

    def execute(self, context):
        ok, msg = export_to_project(context, publish=True)
        context.scene.onora_bridge.last_status = msg
        self.report({"INFO"} if ok else {"ERROR"}, msg)
        return {"FINISHED"} if ok else {"CANCELLED"}


class ONORA_OT_import_asset(bpy.types.Operator):
    bl_idname = "onora.import_asset"
    bl_label = "Import Asset"

    asset_path: bpy.props.StringProperty(default="")

    def execute(self, context):
        props = context.scene.onora_bridge
        project_root = Path(bpy.path.abspath(props.project_dir)).resolve()
        abs_path = (project_root / self.asset_path).resolve()
        if not abs_path.exists():
            self.report({"ERROR"}, f"Missing asset file: {abs_path}")
            return {"CANCELLED"}
        bpy.ops.import_scene.gltf(filepath=str(abs_path))
        props.last_status = f"Imported {abs_path.name}"
        return {"FINISHED"}


class ONORA_OT_refresh_library(bpy.types.Operator):
    bl_idname = "onora.refresh_library"
    bl_label = "Refresh Library"

    def execute(self, context):
        props = context.scene.onora_bridge
        project_root = Path(bpy.path.abspath(props.project_dir)).resolve()
        resp = send_daemon_request(project_root, "list", None, timeout=2.0)
        assets = None
        if resp and resp.get("ok") and isinstance(resp.get("data"), list):
            assets = resp["data"]
        else:
            cmd = [props.onora_binary or "onora", "assets", "list", "--project", str(project_root), "--json"]
            try:
                proc = subprocess.run(cmd, check=False, capture_output=True, text=True, timeout=10)
                payload = json.loads(proc.stdout) if proc.stdout.strip() else {}
                assets = payload.get("assets", [])
            except Exception as exc:
                props.last_status = f"Library error: {exc}"
                self.report({"ERROR"}, props.last_status)
                return {"CANCELLED"}

        props.library_items.clear()
        for entry in assets:
            item = props.library_items.add()
            item.guid = str(entry.get("guid", ""))
            item.name = str(entry.get("name", ""))
            item.path = str(entry.get("path", ""))
            item.asset_type = str(entry.get("asset_type", ""))
            item.collection = str(entry.get("collection", ""))
            item.status = str(entry.get("status", ""))
        props.last_status = f"Library: {len(assets)} asset(s)"
        self.report({"INFO"}, props.last_status)
        return {"FINISHED"}


class ONORA_PT_bridge_panel(bpy.types.Panel):
    bl_label = "Onora Bridge"
    bl_idname = "ONORA_PT_bridge_panel"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "Onora"

    def draw(self, context):
        layout = self.layout
        props = context.scene.onora_bridge
        layout.prop(props, "project_dir")
        layout.prop(props, "export_scope")
        layout.prop(props, "target_collection")
        layout.prop(props, "tags")
        layout.prop(props, "onora_binary")
        layout.prop(props, "live_sync")
        row = layout.row(align=True)
        row.operator("onora.export_live", icon="FILE_REFRESH")
        row.operator("onora.publish", icon="EXPORT")
        layout.operator("onora.refresh_library", icon="ASSET_MANAGER")
        layout.label(text=props.last_status)
        if len(props.library_items) > 0:
            box = layout.box()
            box.prop(props, "library_search", icon="VIEWZOOM")
            q = props.library_search.strip().lower()
            shown = 0
            for item in props.library_items:
                hay = f"{item.name} {item.asset_type} {item.collection} {item.path}".lower()
                if q and q not in hay:
                    continue
                line = box.row(align=True)
                tag = "[E]" if item.status == "error" else ("[W]" if item.status == "warning" else "[OK]")
                line.label(text=f"{tag} [{item.asset_type}] {item.name}")
                if item.asset_type == "mesh":
                    op = line.operator("onora.import_asset", text="Import")
                    op.asset_path = item.path
                shown += 1
                if shown >= 60:
                    box.label(text="Refine search to see more...")
                    break


CLASSES = (
    OnoraLibraryItem,
    OnoraBridgeProps,
    ONORA_OT_export_live,
    ONORA_OT_publish,
    ONORA_OT_import_asset,
    ONORA_OT_refresh_library,
    ONORA_PT_bridge_panel,
)


def onora_poll_daemon_timer():
    global _last_daemon_seq
    try:
        scene = bpy.context.scene
        if not scene or not hasattr(scene, "onora_bridge"):
            return 2.0
        props = scene.onora_bridge
        if not props.project_dir:
            return 2.0
        project_root = Path(bpy.path.abspath(props.project_dir)).resolve()
        if not (project_root / ".onora" / "project.json").exists():
            return 2.0
        resp = send_daemon_request(project_root, "events", {"since": _last_daemon_seq}, timeout=0.25)
        if not resp or not resp.get("ok"):
            return 2.0
        data = resp.get("data") or {}
        latest = int(data.get("latest_seq", _last_daemon_seq))
        events = data.get("events") or []
        if latest > _last_daemon_seq:
            first_poll = _last_daemon_seq == 0
            _last_daemon_seq = latest
            if not first_poll and any(
                ev.get("kind") in ("asset_updated", "scan_complete", "job_finished") for ev in events
            ):
                listed = send_daemon_request(project_root, "list", None, timeout=1.0)
                if listed and listed.get("ok") and isinstance(listed.get("data"), list):
                    props.library_items.clear()
                    for entry in listed["data"]:
                        item = props.library_items.add()
                        item.guid = str(entry.get("guid", ""))
                        item.name = str(entry.get("name", ""))
                        item.path = str(entry.get("path", ""))
                        item.asset_type = str(entry.get("asset_type", ""))
                        item.collection = str(entry.get("collection", ""))
                        item.status = str(entry.get("status", ""))
                    props.last_status = f"Synced {len(props.library_items)} assets from daemon"
    except Exception:
        pass
    return 1.5


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.Scene.onora_bridge = bpy.props.PointerProperty(type=OnoraBridgeProps)
    if on_save_post not in bpy.app.handlers.save_post:
        bpy.app.handlers.save_post.append(on_save_post)
    if not bpy.app.timers.is_registered(onora_poll_daemon_timer):
        bpy.app.timers.register(onora_poll_daemon_timer, first_interval=1.5, persistent=True)


def unregister():
    if bpy.app.timers.is_registered(onora_poll_daemon_timer):
        bpy.app.timers.unregister(onora_poll_daemon_timer)
    if on_save_post in bpy.app.handlers.save_post:
        bpy.app.handlers.save_post.remove(on_save_post)
    del bpy.types.Scene.onora_bridge
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)


if __name__ == "__main__":
    register()
