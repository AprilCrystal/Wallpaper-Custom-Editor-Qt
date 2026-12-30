"""Dependency-free CLI/MCP contract check with a synthetic project."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import base64
import hashlib
import json
import math
import struct
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run(exe, *args, lines=()):
    payload = b"".join(json.dumps(x).encode() + b"\n" for x in lines)
    out = subprocess.run([exe, *args], input=payload, capture_output=True, timeout=30)
    if out.returncode:
        raise RuntimeError(out.stderr.decode(errors="replace") or str(out.returncode))
    return [json.loads(line) for line in out.stdout.splitlines()]


def request(tool, **args):
    return {"name": tool, "arguments": args}


def rpc(i, method, **params):
    msg = {"jsonrpc": "2.0", "method": method, "params": params}
    if i is not None:
        msg["id"] = i
    return msg


SCRIPT = "return input.cursorWorldPosition;"
CAPTION = '云层 "A"\n第二行'


def editor_requests(work, files, raw, mcp):
    # Keep the original scene, preview digests and history assertions independent.
    editor = work / "editor"
    shutil.copytree(files.parent, editor)
    layers = raw["objects"][:2] + [
        {"id": 10, "text": {"value": "old", "script": SCRIPT}, "visible": False},
        {"id": 11, "particle": "particles/../outside.json"},
        {"id": 12, "particle": "particles/snow.json", "effects": [{"file": "effects/audio-bars.json"}]},
    ]
    (editor / "files/scene.json").write_bytes(json.dumps(dict(raw, objects=layers)).encode())
    (work / "library/particles").mkdir(parents=True)
    (work / "library/particles/snow.json").write_bytes(b'{"children":[]}')
    # Never start a real player or execute the synthetic project in this test.
    missing = str(work / "wallpaper64.exe")
    player = {} if mcp else {"player": missing}
    return {
        "open": request("scene_open", input="editor", discard=True),
        "initial": request("canvas_state"),
        "hits": request("canvas_hits", x=1.5, y=0.5),
        "hole": request("canvas_hits", x=2.5, y=1.5),
        "reject_hits": request("canvas_hits", x=1.5),
        "hit": request("canvas_select", x=1.5, y=0.5),
        "group_parent": request("canvas_select",id=8,toggle=True),
        "group_ids": request("canvas_selection"),
        "group_view": request("canvas_view",dx=-10,dy=15,factor=1.2),
        "group_reset": request("canvas_view"),
        "group_removed": request("canvas_select",id=8,toggle=True),
        "reject_direction": request("canvas_nudge",direction="diagonal"),
        "guides_default": request("canvas_guides"),
        "guides_on": request("canvas_guides", grid=True, thirds=True, spacing=32, snap=True),
        "align": request("canvas_align", dx=0.1, dy=-0.2),
        "reject_spacing": request("canvas_guides", spacing=0),
        "reject_guide_scale": request("canvas_align", dx=1, dy=0, scale=-1),
        "guides_off": request("canvas_guides", grid=False, thirds=False, spacing=64, snap=False),
        "transparent": request("canvas_select", x=2.5, y=1.5),
        "reject_unselected": request("canvas_drag", dx=1, dy=1),
        "select": request("canvas_select", id=7),
        "reject_id": request("canvas_select", id=999),
        "reject_mixed": request("canvas_select", id=7, x=1, y=1),
        "reject_partial": request("canvas_select", x=1),
        "reject_vector": request("canvas_transform", x=2, scaleX="2"),
        "reject_visible": request("canvas_visible", visible=0),
        "reject_opacity": request("canvas_opacity", opacity=1.25),
        "reject_text": request("canvas_text", text="not a text layer"),
        "unchanged": request("canvas_state"),
        "clean": request("scene_status"),
        "add_ancestor": request("canvas_select", id=8, toggle=True),
        "nudge_family": request("canvas_nudge", direction="right"),
        "child_once": request("canvas_state", id=7),
        "undo_family": request("scene_undo"),
        "restored_child": request("canvas_state", id=7),
        "transform": request("canvas_transform", id=8, x=2, y=1, scaleX=2, scaleY=3, rotation=90),
        "undo": request("scene_undo"),
        "original_parent": request("scene_get", id=8),
        "redo": request("scene_redo"),
        "parent": request("canvas_state", id=8),
        "child": request("canvas_select", id=7),
        "drag": request("canvas_drag", dx=1.5, dy=1),
        "hide": request("canvas_visible", visible=False),
        "fade": request("canvas_opacity", opacity=0.375),
        "unselect": request("canvas_select"),
        "cleared": request("canvas_state"),
        "text": request("canvas_text", id=10, text=CAPTION),
        "edited": request("scene_status"),
        "catalog": request("asset_list"),
        "package": request("asset_list", id=7),
        "export": request("asset_extract", id=7, output="assets"),
        "linked": request("asset_list", id=12, root="library"),
        "copy": request("asset_extract", id=12, root="library", output="snow"),
        "reject_overwrite": request("asset_extract", id=12, output="assets"),
        "reject_path": request("asset_extract", id=11, root="library", output="unsafe"),
        "after_assets": request("scene_status"),
        "packed": request("project_export", output="independent", title="新场景"),
        "loose": request("project_export", output="editable", format="loose", preview=False),
        "reject_overwrite_project": request("project_export", output="independent"),
        "reject_format": request("project_export", output="invalid", format="other"),
        "reject_cover": request("project_export", output="invalid", preview=1),
        "reject_title": request("project_export", output="invalid", title="  "),
        "after_project": request("scene_status"),
        "after_selection": request("canvas_state"),
        "native_idle": request("native_status"),
        "reject_check_no_player": request("native_check"),
        "reject_no_player": request("native_start"),
        "reject_other_exe": request("native_start", player=str(work / "original.pkg")),
        "reject_relative": request("native_start", player="wallpaper32.exe"),
        "reject_missing_player": request("native_start", player=missing),
        "reject_small": request("native_start", width=319, **player),
        "reject_large": request("native_start", height=1081, **player),
        "reject_scratch": request("native_start", scratchRoot="..", **player),
        "reject_mode": request("native_mode", mode="edit"),
        "reject_zoom": request("native_zoom", factor=1.2),
        "reject_click": request("native_click"),
        "reject_drag": request("native_drag", dx=1, dy=0),
        "reject_pick": request("native_pick", x=1, y=2),
        "reject_live_transform": request("native_transform", rotation=5),
        "reject_refresh": request("native_refresh"),
        "reject_target": request("native_click", hwnd=42),
        "reject_focus": request("native_focus"),
        "reject_window": request("native_focus", windowName="other"),
        "reject_fast": request("native_frame", timeoutMs=99),
        "reject_slow": request("native_frame", timeoutMs=30001),
        "reject_fraction": request("native_frame", timeoutMs=100.5),
        "reject_frame": request("native_frame", timeoutMs=100, metadataOnly=True),
        "reject_frame_save": request("native_frame", timeoutMs=100, output="native.png"),
        "reject_frame_conflict": request("native_frame", output="native.png", metadataOnly=True),
        "native_stop": request("native_stop"),
        "native_after": request("native_status"),
        "after_native": request("scene_status"),
        "native_selection": request("canvas_state"),
        "save": request("scene_save", output="edited.pkg"),
        "reopen": request("scene_open", input="edited.pkg"),
        "reset": request("canvas_state"),
        "restored": request("canvas_state", id=7),
        "caption": request("scene_get", id=10, path="/text"),
        "open_project": request("scene_open", input="independent/project.json"),
        "packed_text": request("scene_get", id=10, path="/text"),
        "open_directory": request("scene_open", input="editable"),
        "loose_text": request("scene_get", id=10, path="/text"),
        "repack": request("scene_save", output="loose.pkg"),
        "close": request("scene_close"),
        "native_closed": request("native_status"),
        "native_stopped_again": request("native_stop"),
        "structure_open": request("scene_open",input="edited.pkg"),
        "duplicate_layer": request("layer_duplicate", id=8),
        "add_original": request("canvas_select",id=8,toggle=True),
        "group_layer": request("layer_group",name="Pair"),
        "order_layer": request("layer_order",direction="front"),
        "lock_group": request("layer_lock",locked=True),
        "locked_child": request("canvas_state",id=7),
        "reject_locked_move": request("canvas_drag",id=7,dx=2,dy=1),
        "reject_locked_delete": request("layer_delete"),
        "unlock_group": request("layer_lock",locked=False),
        "delete_group": request("layer_delete"),
        "restore_group": request("scene_undo"),
        "restored_tree": request("scene_tree"),
        "reopen_final": request("scene_open", input="edited.pkg", discard=True),
    }


def check_editor(results, work, files, entry):
    for case, value in results.items():
        assert (value is None) == case.startswith("reject_"), (case, value)
    for case in ("initial", "transparent", "unselect", "cleared", "reset"):
        assert results[case] == {"selected": False}, case
    assert results["hits"]["id"] == 7 and results["hits"]["source"] == "document"
    assert not results["hits"]["limited"]
    assert [(c["id"], c["boundsOnly"]) for c in results["hits"]["candidates"]] == [(8, True), (7, False)]
    assert "id" not in results["hole"] and all(c["boundsOnly"] for c in results["hole"]["candidates"])
    assert [c["id"] for c in results["hole"]["candidates"]] == [8, 7]
    assert results["hit"] == results["select"] == results["unchanged"]
    assert results["clean"] == results["open"]

    def state(case, layer, x, y, cx, cy, sx=1, sy=1, degrees=0):
        item = results[case]
        assert item["selected"] is True and item["id"] == layer and "text" not in item
        for key, expected in dict(x=x, y=y, canvasX=cx, canvasY=cy, scaleX=sx, scaleY=sy,
                                  rotation=degrees).items():
            assert math.isclose(item[key], expected, abs_tol=1e-6), (case, key, item)

    assert results["group_ids"] == {"ids":[7,8]}
    assert results["duplicate_layer"]["changed"] and results["order_layer"]["changed"]
    group, = results["group_layer"]["ids"]
    assert results["locked_child"]["locked"] and results["delete_group"] == {"ids":[], "changed":True}
    assert results["restore_group"]["objects"] == 8
    tree = {node["id"]:node for node in results["restored_tree"]["nodes"]}
    assert tree[8]["parent"]==group and tree[7]["parent"]==8 and not tree[7]["locked"]
    assert results["group_removed"]["id"] == 7
    assert results["group_view"] == dict(dx=-10,dy=15,zoom=1.2)
    assert results["group_reset"] == dict(dx=0,dy=0,zoom=1)
    assert results["guides_default"] == results["guides_off"] == dict(grid=False, thirds=False, smart=True, snap=False, spacing=64)
    assert results["guides_on"]["spacing"] == 32 and results["guides_on"]["snap"]
    assert "vertical" in results["align"] and "horizontal" in results["align"]
    # A selected child inherits its selected parent's translation exactly once.
    state("nudge_family", 8, 2, 3, 2, 1)
    state("child_once", 7, 1, 0, 3, 1)
    assert results["undo_family"]["undoCount"] == 0 and results["restored_child"] == results["hit"]
    state("hit", 7, 1, 0, 2, 1)
    assert results["hit"]["visible"] is True and results["hit"]["opacity"] == 1
    state("transform", 8, 2, 1, 2, 3, 2, 3, 90)
    assert results["undo"]["undoCount"] == 0 and results["redo"]["undoCount"] == 1
    assert results["original_parent"] == {"value": {"id": 8, "origin": "1 3 0"}}
    assert results["parent"] == results["transform"]
    # The rotated and nonuniformly scaled parent maps local (-0.5, -0.5) to canvas (1.5, 1).
    state("child", 7, 1, 0, 2, 1)
    state("drag", 7, 0.5, -0.5, 3.5, 2)
    assert results["hide"]["visible"] is False and results["hide"]["opacity"] == 1
    assert results["fade"]["opacity"] == 0.375 and results["fade"]["visible"] is False
    assert results["text"]["id"] == 10 and results["text"]["text"] == CAPTION
    assert results["edited"] == results["after_assets"] and results["edited"]["undoCount"] == 5
    assert not results["reopen"]["dirty"] and results["restored"] == results["fade"]
    assert results["caption"] == {"value": {"script": SCRIPT, "value": CAPTION}}
    assert results["after_project"] == results["edited"] and results["after_selection"] == results["text"]
    assert results["packed_text"] == results["loose_text"] == results["caption"]
    assert results["packed"]["title"] == "新场景" and results["packed"]["entry"] == "scene.pkg"
    assert results["loose"]["title"] == "editable" and results["loose"]["entry"] == "scene.json"
    assert (work / "independent/preview.png").read_bytes().startswith(b"\x89PNG")
    assert not (work / "editable/preview.png").exists() and not (work / "invalid").exists()
    assert (work / "edited.pkg").read_bytes() == (work / "independent/scene.pkg").read_bytes()
    assert (work / "edited.pkg").read_bytes() == (work / "loose.pkg").read_bytes()

    counts = results["catalog"]["counts"]
    assert counts["blocked"] == counts["mouse"] == counts["audioBars"] == 1
    assert not results["catalog"]["libraryEnabled"] and counts["missing"] == 2
    paths = {"model.json", "pass.json", entry}
    assert {link["path"] for link in results["package"]["links"]} == paths
    assert results["export"]["files"] == results["package"]["counts"]["package"] == 3
    for path in paths:
        assert (work / "assets/files" / path).read_bytes() == (files / path).read_bytes()
    manifest = json.loads((work / "assets/asset.json").read_bytes())
    assert manifest["object"]["id"] == 7 and manifest["object"]["alpha"] == 0.375
    assert results["linked"]["libraryEnabled"] and results["linked"]["counts"]["engine"] == 1
    assert results["copy"]["files"] == 1
    assert (work / "snow/files/particles/snow.json").read_bytes() == b'{"children":[]}'
    assert not (work / "unsafe").exists()


def check_native(results, errors, work, mcp):
    for key in ("native_idle", "native_after", "native_closed"):
        assert results[key]["active"] is False and results[key]["stale"] is False
    assert not results["native_stop"]["active"] and not results["native_stopped_again"]["active"]
    assert results["after_native"] == results["edited"]
    assert results["native_selection"] == results["text"]
    assert not (work / "native.png").exists()
    assert "width" in errors["reject_small"] and "height" in errors["reject_large"]
    assert "scratchRoot" in errors["reject_scratch"]
    assert errors["reject_focus"] and "windowName" in errors["reject_window"]
    for case in ("reject_fast", "reject_slow", "reject_fraction"):
        assert "timeoutMs" in errors[case]
    assert "metadataOnly" in errors["reject_frame_conflict"]
    if mcp:
        assert "--player" in errors["reject_no_player"]
        for case in ("reject_other_exe", "reject_relative", "reject_missing_player"):
            assert errors[case] == "Unknown or invalid argument: player"
    else:
        assert "player" in errors["reject_no_player"]
        assert "full local player path" in errors["reject_other_exe"]
        assert "full local player path" in errors["reject_relative"]
        assert "wallpaper64.exe" in errors["reject_missing_player"]


def authoring_requests(work):
    # Keep the shader fixture local. Only its parameter declarations are read.
    directory = work / "authoring/assets/effects/scroll"
    dependencies = ["materials/effects/scroll.json", "shaders/effects/scroll.frag", "shaders/effects/scroll.vert"]
    for subdir in ("materials/effects", "shaders/effects"):
        (directory / subdir).mkdir(parents=True)
    (directory / "effect.json").write_text(json.dumps(dict(
        version=1, name="Example", passes=[{"material": dependencies[0]}], dependencies=dependencies)))
    (directory / dependencies[0]).write_text('{"passes":[{"shader":"effects/scroll"}]}')
    (directory / dependencies[1]).write_text(
        'uniform sampler2D g_Texture1; // {"mode":"opacitymask","combo":"MASK"}')
    preset = work / "authoring/assets/presets/fixture"
    (preset / "particles").mkdir(parents=True)
    (preset / "materials").mkdir()
    (preset / "particles/test.json").write_text('{"material":"materials/test.json"}')
    (preset / "materials/test.json").write_text('{}')
    (preset / "preset.json").write_text(json.dumps(dict(variants=[dict(
        objects=[dict(particle="particles/test.json", name="Example")],
        dependencies=["particles/test.json", "materials/test.json"])])))
    (directory / dependencies[2]).write_text(
        'uniform float g_X; // {"material":"speedx","label":"X speed","default":0.2,"range":[-2,2]}\n')
    fresh = dict(title="测试作品", width=64, height=48, background="#2468AC")
    effect = dict(root="authoring/assets", id=1, name="scroll")
    shader=dict(name="Probe",passes=[dict(key="one",inputs=["last"],scale=1,
        vertex="attribute vec3 a_Position; void main(){gl_Position=vec4(a_Position,1.0);}",
        fragment="uniform sampler2D g_Texture0; void main(){gl_FragColor=texSample2D(g_Texture0,vec2(0.5,0.5));}")])
    return {
        "close_before_create": request("scene_close"),
        "blend_modes": request("canvas_blend_modes"),
        "templates": request("effect_list", root="authoring/assets"),
        "reject_no_doc": request("image_import", path="scene.png"),
        "fresh": request("scene_new", **fresh),
        "empty_controls": request("scene_controls"),
        "empty_tex": request("tex_list"),
        "empty_render": request("scene_preview", metadataOnly=True),
        "reject_short": request("scene_new", **dict(fresh, height=15)),
        "reject_huge": request("scene_new", **dict(fresh, width=8193)),
        "reject_fractional": request("scene_new", **dict(fresh, width=16.5)),
        "reject_background": request("scene_new", **dict(fresh, background="red")),
        "reject_filename": request("image_import", path="original.pkg"),
        "still_empty": request("scene_status"),
        "authoring_budget": request("cache_set", limitMiB=1),
        # scene.png was created by the existing preview fixture, without Pillow.
        "added_image": request("image_import", path="scene.png", name="导入图层"),
        "image_status": request("scene_status"),
        "image_state": request("canvas_state"),
        "image_tex": request("tex_list"),
        "image_pixels": request("layer_preview", id=1, metadataOnly=True),
        "populated_cache": request("cache_status"),
        "reject_replace": request("scene_new", **fresh),
        "reject_invalid_replace": request("scene_new", **dict(fresh, title="  ", discard=True)),
        "reject_not_found": request("effect_add", **dict(effect, name="unavailable")),
        "reject_effect_path": request("effect_add", **dict(effect, name="../scroll")),
        "reject_wrong_layer": request("effect_add", **dict(effect, id=99)),
        "reject_wrong_params": request("effect_add", parameters=[], **effect),
        "reject_nested_param": request("effect_add", parameters={"speedx": {"value": 1}}, **effect),
        "reject_bad_param": request("effect_add", parameters={"speedx": True}, **effect),
        "reject_unknown_param": request("effect_add", parameters={"unknown": 1}, **effect),
        "reject_out_of_range": request("effect_add", parameters={"speedx": 10}, **effect),
        "unchanged_image": request("scene_status"),
        "still_selected": request("canvas_state"),
        "unchanged_cache": request("cache_status"),
        "clear_selection": request("canvas_select"),
        "custom_program": request("effect_program",id=1),
        "custom_check": request("effect_build",id=1,program=shader,validateOnly=True),
        "reject_custom_key": request("effect_build",id=1,program=dict(shader,unused="")),
        "reject_custom_slot": request("effect_build",id=1,program=dict(shader,passes=[dict(shader["passes"][0],inputs=["bad"])])),
        "custom_write": request("effect_build",id=1,program=shader),
        "custom_get": request("effect_program",id=1,index=0),
        "reject_custom_stale": request("effect_build",id=1,index=0,program=shader,expected="old"),
        "custom_undo": request("scene_undo"),
        "added_effect": request("effect_add", parameters={"speedx": 0.3}, **effect),
        "effect_state": request("canvas_state"),
        "effect_cache": request("cache_status"),
        "effect_status": request("scene_status"),
        "with_effect": request("scene_get", id=1),
        "effect_graph": request("scene_resources", id=1),
        "undo_effect": request("scene_undo"),
        "undo_graph": request("scene_resources", id=1),
        "undo_image": request("scene_undo"),
        "removed_selection": request("canvas_state"),
        "removed_tex": request("tex_list"),
        "reject_gone": request("layer_preview", id=1, metadataOnly=True),
        "redo_image": request("scene_redo"),
        "restored_tex": request("tex_list"),
        "restored_pixels": request("layer_preview", id=1, metadataOnly=True),
        "redo_effect": request("scene_redo"),
        "restored_graph": request("scene_resources", id=1),
        "reused_effect": request("effect_add", **effect),
        "reject_no_draft": request("mask_apply"),
        "reject_unknown_mask": request("mask_open",id=1,index=0,slot=0),
        "draft": request("mask_open",id=1,index=0,slot=1),
        "reject_second_draft": request("mask_open",id=1,index=1,slot=1),
        "reject_point": request("mask_stroke",points=[dict(x=1,y=0),dict(x=4,y=0)]),
        "reject_invalid_point": request("mask_stroke",points=[dict(x=1)]),
        "reject_empty_stroke": request("mask_stroke",points=[]),
        "reject_angle": request("mask_stroke",points=[dict(x=1,y=1)],angle=70),
        "draft_blank": request("mask_preview",metadataOnly=True),
        "draft_paint": request("mask_stroke",points=[dict(x=0,y=1),dict(x=3,y=1)],radius=0.5,strength=.5),
        "draft_preview": request("mask_preview",metadataOnly=True),
        "draft_overlay": request("mask_preview",overlay=True,metadataOnly=True),
        "draft_undo": request("mask_undo"),
        "draft_redo": request("mask_redo"),
        "draft_apply": request("mask_apply"),
        "draft_opened": request("mask_open",id=1,index=0,slot=1),
        "draft_reopened": request("mask_preview",metadataOnly=True),
        "draft_erase": request("mask_stroke",points=[dict(x=1,y=1)],erase=True,radius=1),
        "draft_cancel": request("mask_cancel"),
        "draft_restore": request("scene_undo"),
        "reject_external_missing": request("effect_audio_source", id=1, index=0, mode="external", texture="materials/test.tex"),
        "reject_bad_slot": request("effect_mask", id=1, index=0, slot=2, clear=True),
        "reject_bad_combo": request("effect_update", id=1, index=0, combos={"MASK":1}),
        "reject_bad_value": request("effect_update", id=1, index=0, parameters={"speedx":10}),
        "reject_bad_move": request("effect_move", id=1, index=0, to=2),
        "before_batch": request("scene_status"),
        "reject_bad_batch": request("effect_batch",id=1,steps=[{"index":0,"parameters":{"speedx":0.4}},{"index":12,"visible":True}]),
        "reject_empty_batch": request("effect_batch",id=1,steps=[]),
        "after_bad_batch": request("scene_status"),
        "batch": request("effect_batch",id=1,steps=[{"index":0,"parameters":{"speedx":0.4}},
                        {"index":0,"parameters":{"speedx":0.59},"visible":False},{"index":1,"visible":False}]),
        "batch_stack": request("effect_stack",id=1),
        "batch_undo": request("scene_undo"),
        "stack_changed": request("effect_update", id=1, index=0, parameters={"speedx":0.6}, visible=False),
        "stack_mask": request("effect_mask", id=1, index=0, slot=1, path="scene.png"),
        "stack_moved": request("effect_move", id=1, index=0, to=1),
        "stack_removed": request("effect_remove", id=1, index=0),
        "stack_result": request("effect_stack", id=1),
        "stack_follow": request("component_follow", id=1, enabled=True),
        "stack_cursor": request("effect_stack", id=1),
        "parts": request("component_list", root="authoring/assets"),
        "part": request("component_add", name="fixture/0", root="authoring/assets"),
        "part_updated": request("particle_update", id=4, parameters={"size":2}),
        "part_result": request("effect_stack", id=4),
        "element_library": request("particle_templates", root="authoring/assets"),
        "part_graph": request("particle_get", id=4),
        "part_draft": request("particle_get", id=4, steps=[
            dict(op="set", section="system", values=dict(maxcount=125))]),
        "part_fields": request("particle_fields", id=4, section="instance"),
        "reject_particle_path": request("particle_edit", id=4, steps=[
            dict(op="set", section="system", node="0", values=dict(maxcount=1))]),
        "reject_particle_field": request("particle_edit", id=4, steps=[
            dict(op="set", section="system", values=dict(maxcount=2)),
            dict(op="set", section="system", values=dict(script="no"))]),
        "part_unchanged": request("particle_get", id=4),
        "part_system": request("particle_edit", id=4, steps=[
            dict(op="set", section="system", values=dict(maxcount=125))]),
        "part_committed": request("particle_get", id=4),
        "part_restore": request("scene_undo"),
        "part_roundtrip": request("particle_get", id=4),
        "reject_bad_particle": request("particle_update", id=4, parameters={"size":-1}),
        **{f"undo_stack_{i}": request("scene_undo") for i in range(7)},
        "undo_reused_effect": request("scene_undo"),
        "created_project": request("project_export", output="created", format="loose", preview=False),
        "save_new": request("scene_save", output="created.pkg"),
        "reopen_new": request("scene_open", input="created.pkg"),
        "persisted_effect": request("scene_get", id=1),
        "persisted_pixels": request("layer_preview", id=1, metadataOnly=True),
        "more_images": request("image_import", path="scene.png"),
        "guide_scene": request("scene_preview", metadataOnly=True),
        "guide_ui": request("ui_preview", metadataOnly=True),
        "snap_grid": request("canvas_guides", grid=True, thirds=True, snap=True, spacing=16),
        "guide_ui_on": request("ui_preview", metadataOnly=True),
        "guide_scene_on": request("scene_preview", metadataOnly=True),
        "guide_start": request("canvas_state"),
        "guide_probe": request("canvas_align", dx=15.75, dy=0.25),
        "guide_move": request("canvas_drag", dx=15.75, dy=0.25),
        "guide_undo": request("scene_undo"),
        "guide_end": request("canvas_state"),
        "restore_guides": request("canvas_guides", grid=False, thirds=False, snap=False, spacing=64),
        "select_both": request("canvas_select",id=1,toggle=True),
        "nudge_right": request("canvas_nudge",direction="right"),
        "nudge_second": request("canvas_select",id=1,toggle=True),
        "nudge_undo": request("scene_undo"),
        "nudge_back": request("canvas_state"),
        "old_source": request("scene_get",id=1),
        "new_source": request("media_replace",id=1,path="scene.png"),
        "asset_checked": request("asset_check",id=1,root="authoring/assets"),
        "reject_bad_repair": request("asset_restore",target="materials/undeclared.tex",path="scene.png",root="authoring/assets"),
        "replace_undo": request("scene_undo"),
        "restored_source": request("scene_get",id=1),
        "replace": request("scene_new", discard=True, **fresh),
        "reset_new": request("canvas_state"),
        "reject_fake_video": request("video_import",path="scene.png"),
        "reject_wrong_video_project": request("video_import",path="project.json"),
        "reject_camera_zoom": request("camera_edit",zoom=0),
        "reject_camera_axis": request("camera_edit",x=1),
        "camera": request("camera_edit",zoom=1.5,x=20,y=0),
        "projection": request("scene_projection"),
        "projected_preview": request("scene_preview",projectDefaults=True,metadataOnly=True),
        "empty_paths": request("camera_path_get",id=1),
        "path_draft": request("camera_path_edit",id=1,validateOnly=True,steps=[dict(op="create",length=30)]),
        "path_preview": request("camera_path_sample",id=1,index=0,frame=15,steps=[
            dict(op="create",length=30),dict(op="key",index=0,frame=30,x=40,y=16,zoom=2)]),
        "path_apply": request("camera_path_edit",id=1,steps=[
            dict(op="create",length=30),dict(op="key",index=0,frame=30,x=40,y=16,zoom=2)]),
        "reject_path_bounds": request("camera_path_sample",id=1,index=0,frame=31),
        "reject_path_stale": request("camera_path_edit",id=1,steps=[dict(op="remove",index=0)],expected="stale"),
        "reject_path_bad": request("camera_path_edit",id=1,steps=[
            dict(op="moveKey",index=0,frame=30,to=14),dict(op="key",index=0,frame=30,zoom=0)]),
        "path_sample": request("camera_path_sample",id=1,index=0,frame=15),
        "path_undo": request("scene_undo"),
        "paths_after": request("camera_path_get",id=1),
        "camera_undo": request("scene_undo"),
        "font_options": request("font_list",root="authoring/assets"),
        "fonts_empty": request("font_check"),
        "new_title": request("text_create",text="WPE",pointSize=6,backgroundColor="#010203",opaqueBackground=True),
        "fonts_title": request("font_check",id=1),
        "title_style": request("text_style",id=1,text="Line One\nLine Two",horizontal="left",vertical="top",
                               letterSpacing=2,lineSpacing=4,limitRows=True,maxRows=1,ellipsis=True),
        "title_view": request("layer_preview",id=1,metadataOnly=True),
        "title_undo": request("scene_undo"),
        "title_initial": request("scene_get",id=1),
        "title_redo": request("scene_redo"),
        "title_saved": request("scene_get",id=1),
        "reject_unknown_font": request("text_style",id=1,font="fonts/missing.ttf"),
        "reject_font_image": request("text_style",id=1,fontPath="scene.png"),
        "reject_short_color": request("text_style",id=1,color="#fff"),
        "new_fill": request("solid_create",width=11,height=9,color="#ff8000"),
        "fill_style": request("surface_style",id=2,height=19,opacity=.75),
        "reject_font_on_solid": request("font_check",id=2),
        "reject_text_on_solid": request("text_style",id=2,text="Wrong"),
        "reject_bad_surface": request("surface_style",id=2,width=8192,height=8192),
        "new_pass": request("compose_create",width=64,height=48),
        "pass_saved": request("scene_get",id=3),
        "back_to_fixture": request("scene_open", input="edited.pkg",discard=True),
        "listed_controls": request("property_list"),
        "reject_control_key": request("property_values",values={"foo":True}),
        "reject_control_type": request("property_values",values={"switch":"false"}),
        "edit_control": request("property_values",values={"switch":False}),
        "reject_controls_pkg": request("scene_save",output="partial.pkg"),
        "edited_defaults": request("scene_controls"),
        "undo_control": request("scene_undo"),
        "redo_control": request("scene_redo"),
        "export_controls": request("project_export",output="with-properties",preview=False,markSaved=True),
        "control_saved": request("scene_status"),
        "control_reopened": request("scene_open",input="with-properties"),
        "same_defaults": request("scene_controls"),
        "blend_new": request("scene_new",discard=True,**fresh),
        "blend_image": request("image_import",path="scene.png"),
        "blend_after": request("canvas_blend",mode=21),
        "reject_blend_unknown": request("canvas_blend",id=1,mode=33),
        "reject_blend_fraction": request("canvas_blend",id=1,mode=3.5),
        "blend_undo": request("scene_undo"),
        "blend_default": request("canvas_state"),
        "blend_redo": request("scene_redo"),
        "blend_result": request("canvas_state"),
        "design_new": request("scene_new",discard=True,**fresh),
        "design_shape": request("solid_create",width=48,height=48,color="#ff0000"),
        "audio_initial": request("audio_list",id=1),
        "reject_band": request("audio_bind",id=1,path="/alpha",response=dict(
            bands=16,first=0,last=16,channel="left",aggregate="mean",low=0,high=1,gain=2)),
        "reject_output": request("audio_bind",id=1,path="/alpha",response=dict(
            bands=16,first=0,last=1,channel="left",aggregate="mean",low=0,high=1.5,gain=2)),
        "audio_attach": request("audio_bind",id=1,path="/alpha",response=dict(
            bands=16,first=0,last=1,channel="left",aggregate="mean",low=.1,high=1,gain=2)),
        "audio_attached": request("audio_list"),
        "audio_script": request("script_get",id=1,path="/alpha"),
        "audio_undo": request("scene_undo"),
        "audio_reverted": request("audio_list"),
        "audio_redo": request("scene_redo"),
        "audio_restored": request("audio_list"),
        "reject_audio_stale": request("audio_bind",id=1,path="/alpha",response=None,expectedHash="old"),
        "audio_detach": request("audio_bind",id=1,path="/alpha",response=None),
        "audio_after": request("script_list"),
        "reject_detach": request("audio_bind",id=1,path="/alpha",response=None),
        "trial_control": request("property_plan",steps=[
            dict(op="add",key="showmark",definition=dict(type="bool",text="Show",value=True))]),
        "new_control": request("property_design",steps=[
            dict(op="add",key="showmark",definition=dict(type="bool",text="Show",value=True))]),
        "trial_applied": request("property_list"),
        "condition_case": request("property_condition",condition="showmark.value",values={"showmark":False}),
        "targets": request("property_targets",id=1),
        "reject_wrong_binding": request("property_bind",id=1,path="/alpha",user="showmark"),
        "new_binding": request("property_bind",id=1,path="/visible",user="showmark"),
        "check_binding": request("scene_get",id=1,path="/visible"),
        "reject_in_use": request("property_design",steps=[dict(op="remove",key="showmark")]),
        "empty_scripts": request("script_list"),
        "script_slots": request("script_targets",id=1),
        "script_templates": request("script_templates"),
        "script_find": request("script_find",source="abc abC abcxy",query="abc",replacement="X",wholeWord=True),
        "script_check": request("script_check",source="export function update(value) { return value && engine.runtime > 0; }",tokens=True),
        "script_complete": request("script_complete",source="const skyValue = 45;",prefix="sky"),
        "script_attach": request("script_edit",id=1,path="/visible",source="export function update(value) { return value && engine.runtime > 0; }"),
        "script_list": request("script_list",id=1),
        "script_read": request("script_get",id=1,path="/visible"),
        "watchpoints": request("script_watchpoints",source="export function update(value) { const f=()=>{return value}; return f(); }"),
        "reject_broken_points": request("script_watchpoints",source="export function update( {"),
        "reject_spectrum": request("native_spectrum",listen=False),
        "reject_untrusted": request("script_watch",id=1,path="/visible",expressions=["value"],trusted=False),
        "reject_script": request("script_edit",id=1,path="/visible",source="export function broken( {"),
        "reject_script_hash": request("script_edit",id=1,path="/visible",source=None,expectedHash="stale"),
        "reject_script_input": request("script_edit",id=1,path="/visible",inputs={"absent":True}),
        "reject_script_slot": request("script_edit",id=1,path="/image",source="export function update(value) { return value && engine.runtime > 0; }"),
        "script_detach": request("script_edit",id=1,path="/visible",source=None),
        "after_detach": request("scene_get",id=1,path="/visible"),
        "tracks_before": request("timeline_list"),
        "animatable": request("timeline_targets",id=1),
        "draft_curve": request("timeline_get",id=1,path="/origin",steps=[dict(op="create",id=1,path="/origin",relative=True)]),
        "no_draft_change": request("timeline_list"),
        "add_keys": request("timeline_edit",steps=[
            dict(op="create",id=1,path="/origin",fps=30,length=60,mode="mirror"),
            dict(op="key",id=1,path="/origin",channel=0,frame=0,value=12),
            dict(op="key",id=1,path="/origin",channel=0,frame=60,value=36)]),
        "tracks": request("timeline_list",id=1),
        "at_frame": request("timeline_sample",id=1,path="/origin",frame=90),
        "reject_overlap": request("timeline_edit",steps=[
            dict(op="key",id=1,path="/origin",channel=0,frame=0,value=1),
            dict(op="move",id=1,path="/origin",keys=[dict(channel=0,frame=60)],offset=-60)]),
        "reject_target": request("timeline_edit",steps=[dict(op="create",id=1,path="/id")]),
        "reject_bad_curve": request("timeline_edit",steps=[dict(op="key",id=1,path="/origin",channel=0,frame=0,back=dict(x=1,y=0))]),
        "reject_untrusted_frame": request("timeline_seek",id=1,path="/origin",frame=1,trusted=False),
        "reject_float_time": request("timeline_edit",steps=[dict(op="key",id=1,path="/origin",channel=0,frame=0.1,value=4)]),
        "at_frame_after": request("timeline_sample",id=1,path="/origin",frame=90),
        "undo_tracks": request("scene_undo"),
        "tracks_end": request("timeline_list"),
        "restore_fixture": request("scene_open",input="edited.pkg",discard=True),
    }


def rig_requests(work):
    # Independent, unskinned triangle with no third-party assets.
    files=work/"mesh/files"
    (files/"models").mkdir(parents=True)
    (files/"materials").mkdir()
    mdl=bytearray(b"MDLV0023\0"+struct.pack("<3I",9,1,1)+b"materials/m.json\0")
    mdl.extend(struct.pack("<I6fII",0,0,0,0,0,0,0,15,3*48))
    for x,y in [(-5,-5),(5,-5),(5,5)]:
        mdl.extend(struct.pack("<12f",x,y,0,0,0,1,1,0,0,1,.5+x/10,.5-y/10))
    mdl.extend(struct.pack("<I3HBBIB",6,0,1,2,0,0,0,0))
    (files/"models/m.mdl").write_bytes(mdl)
    (files/"models/m.json").write_text('{"material":"materials/m.json","puppet":"models/m.mdl"}')
    (files/"materials/m.json").write_text('{"passes":[]}')
    (files/"scene.json").write_text('{"objects":[{"id":27,"image":"models/m.json","size":"10 10"}]}')
    (files.parent/"wpe-package.json").write_text(json.dumps(dict(format="wpe-pkg-1",version="PKGV0024",
        entries=["scene.json","models/m.json","models/m.mdl","materials/m.json"])))
    change=[dict(op="vertex",index=2,x=2)]
    recipe=dict(columns=4,rows=3,bones=[dict(name="根",x=0,y=-1),dict(parent=0,x=0,y=1)],
                motions=[dict(name="形变",lastFrame=4,mode="mirror",fps=24)])
    steps=[dict(op="frame",clip=1,bone=1,frame=4,angle=-45),
           dict(op="tween",clip=1,bone=1,frame=0,end=4,easing="linear")]
    return {
        "skin_new": request("scene_new",title="Mesh",width=256,height=128,background="#303030",discard=True),
        "skin_layer": request("image_import",path="scene.png"),
        "skin_original": request("rig_source",id=1),
        "reject_skin_parent": request("rig_create",id=1,recipe=dict(recipe,bones=[dict(x=0,y=1,parent=0)])),
        "reject_skin_stale": request("rig_create",id=1,recipe=recipe,expected="old"),
        "reject_skin_badstep": request("rig_create",id=1,recipe=recipe,steps=[dict(op="vertex",index=20,x=5)]),
        "skin_check": request("rig_create",id=1,recipe=recipe,steps=steps,validateOnly=True),
        "skin_future": request("rig_pose",id=1,clip=1,frame=2,recipe=recipe,steps=steps),
        "skin_before": request("rig_preview",id=1,recipe=recipe,steps=steps,metadataOnly=True),
        "skin_empty": request("rig_list"),
        "skin_create": request("rig_create",id=1,recipe=recipe,steps=steps),
        "skin_now": request("rig_pose",id=1,clip=1,frame=2),
        "skin_info": request("rig_get",id=1),
        "reject_skin_repeat": request("rig_create",id=1,recipe=recipe),
        "skin_undo": request("scene_undo"),
        "skin_restore": request("rig_source",id=1),
        "skin_redo": request("scene_redo"),
        "skin_again": request("rig_get",id=1),
        "mesh_open": request("scene_open",input="mesh",discard=True),
        "mesh_layers": request("rig_list"),
        "mesh_info": request("rig_get",id=27),
        "mesh_pose": request("rig_pose",id=27),
        "mesh_sheet": request("rig_preview",id=27,texture=False,width=300,height=200,metadataOnly=True),
        "reject_mesh_weights": request("rig_preview",id=27,texture=False,weights=True,metadataOnly=True),
        "mesh_draft": request("rig_mesh",id=27,steps=change),
        "reject_mesh_index": request("rig_mesh",id=27,start=4),
        "reject_mesh_stale": request("rig_edit",id=27,steps=change,expected="stale"),
        "reject_mesh_bone": request("rig_edit",id=27,steps=change+[dict(op="bind",bone=0,y=10)]),
        "mesh_before": request("rig_mesh",id=27),
        "mesh_change": request("rig_edit",id=27,steps=change),
        "mesh_after": request("rig_mesh",id=27),
        "mesh_undo": request("scene_undo"),
        "mesh_reverted": request("rig_get",id=27),
    }


def check_authoring(results, png_hash):
    assert results["skin_original"]==results["skin_restore"] and not results["skin_empty"]["layers"]
    assert results["skin_check"]["wouldChange"] and not results["skin_check"]["changed"]
    assert results["skin_check"]["sha256"]==results["skin_create"]["sha256"] and results["skin_create"]["changed"]
    assert results["skin_future"]==results["skin_now"] and results["skin_before"]["texture"]
    assert abs(results["skin_now"]["bones"][1]["angles"][2]+22.5)<.0001
    assert results["skin_info"]==results["skin_again"] and results["skin_info"]["vertices"]==20
    assert results["skin_info"]["bones"][0]["name"]=="根" and results["skin_info"]["triangles"]==24
    assert results["mesh_sheet"]["renderWidth"]==300 and not results["mesh_sheet"]["texture"]
    assert results["mesh_info"]==results["mesh_reverted"]
    assert results["mesh_pose"]["bones"]==[] and results["mesh_layers"]["layers"][0]["vertices"]==3
    assert results["mesh_before"]["vertices"][2]["position"]==[5,5,0]
    assert results["mesh_change"]["changed"] and results["mesh_after"]==results["mesh_draft"]
    assert results["mesh_after"]["vertices"][2]["position"]==[2,5,0]
    assert results["custom_program"]["editable"]==[] and len(results["custom_program"]["textures"])==1
    assert not results["custom_check"]["changed"] and results["custom_write"]["changed"]
    assert results["custom_check"]["file"]==results["custom_write"]["file"]
    assert results["custom_write"]["expected"]==results["custom_get"]["expected"]
    assert results["custom_get"]["program"]["name"]=="Probe" and results["custom_undo"]["undoCount"]==1
    assert results["new_source"]["previousModel"] == results["old_source"]["value"]["image"]
    assert results["old_source"] == results["restored_source"]
    assert results["before_batch"]==results["after_bad_batch"] and results["batch"]["changed"]
    assert results["batch_undo"]["undoCount"]==results["before_batch"]["undoCount"]
    assert results["batch_stack"]["effects"][0]["passes"][0]["parameters"]["speedx"]==0.59
    assert all(not v["visible"] for v in results["batch_stack"]["effects"][:2])
    assert results["trial_control"]==results["trial_applied"] and results["new_control"]["changed"]
    assert results["condition_case"]["state"]=="hidden" and not results["condition_case"]["visible"]
    assert any(t["path"]=="/visible" for t in results["targets"]["targets"])
    assert results["new_binding"]["changed"] and results["check_binding"]["value"]["user"]=="showmark"
    assert results["empty_scripts"]["count"]==0 and results["script_list"]["count"]==1
    assert results["script_list"]["scripts"][0]["sha256"]==results["script_check"]["sha256"]
    points = results["watchpoints"]["events"]
    assert len(points)==1 and points[0]["parameters"]==["value"] and points[0]["returns"]==[1]
    assert points[0]["variables"]==["f"] and points[0]["lines"]==[1]
    assert results["script_find"]["source"]=="X X abcxy" and results["script_find"]["count"]==2
    assert results["script_check"]["events"]==["update"] and results["script_check"]["tokens"]
    assert results["script_complete"]["items"][0]["name"]=="skyValue"
    assert results["script_attach"]["changed"] and results["script_read"]["user"]=="showmark"
    assert results["script_detach"]["changed"] and results["after_detach"]==results["check_binding"]
    assert any(i["path"]=="/origin" for i in results["animatable"]["targets"])
    assert results["draft_curve"]["animation"]["relative"]
    assert results["tracks_before"]==results["no_draft_change"]==results["tracks_end"]
    assert results["add_keys"]["changed"] and results["tracks"]["keys"]==4
    assert results["at_frame"]==results["at_frame_after"] and results["at_frame"]["values"][0]==24
    assert results["listed_controls"]["live"]==1
    assert results["edit_control"]["changed"] and results["edit_control"]["requiresProject"]
    assert results["edited_defaults"]["controls"]["switch"]["value"] is False
    assert not results["undo_control"]["dirty"] and results["redo_control"]["dirty"]
    assert results["same_defaults"]==results["edited_defaults"] and not results["control_saved"]["dirty"]
    assert "missingAssets" in results["asset_checked"]
    assert results["empty_paths"]==results["paths_after"] and results["empty_paths"]["count"]==0
    assert results["path_draft"]["validateOnly"] and results["path_apply"]["source"]=="package"
    assert results["path_preview"]==results["path_sample"]
    assert [results["path_sample"][k] for k in ("x","y","zoom")]==[30,8,1.75]
    assert "fonts" in results["font_options"]
    assert results["fonts_empty"]["total"] == 0
    checked = results["fonts_title"]
    assert checked["total"] == 1 and checked["mode"] == "stored-text"
    assert checked["layers"][0]["id"] == 1 and checked["layers"][0]["details"]["drawFamilies"]
    assert results["new_title"]["id"] == 1 and results["new_title"]["created"]
    assert results["title_style"]["changed"] and results["title_view"]["truncated"]
    assert results["title_view"]["rows"] == 1 and results["title_view"]["left"] == -8
    assert results["title_initial"]["value"]["text"] == "WPE"
    title = results["title_saved"]["value"]
    assert title["text"] == "Line One\nLine Two" and title["spacing"] == "2 4" and title["opaquebackground"]
    assert results["new_fill"]["id"] == 2 and results["fill_style"]["size"] == "11 19"
    assert results["new_pass"]["id"] == 3 and results["pass_saved"]["value"]["copybackground"]
    assert results["camera"]["created"] and results["projection"]["appliedCamera"]
    assert results["projection"]["activeCamera"]==results["camera"]["id"]
    assert results["projection"]==results["projected_preview"]["projection"]
    assert results["camera_undo"]["objects"]==0 and not results["camera_undo"]["dirty"]
    rgba=bytes.fromhex("000000ff")*4 + bytes.fromhex("800000ff")*4 + bytes.fromhex("000000ff")*8
    mask=hashlib.sha256(rgba).hexdigest()
    assert results["draft_preview"]["rgbaSha256"]==results["draft_reopened"]["rgbaSha256"]==mask
    assert results["draft_overlay"]["rgbaSha256"]!=mask
    assert not results["draft_undo"]["dirty"] and results["draft_redo"]["dirty"]
    assert results["draft_apply"]["changed"] and results["draft_cancel"]["cancelled"]
    assert results["draft_blank"]["undoCount"]==0 and results["draft_opened"]["texture"].startswith("masks/")
    e, = results["stack_result"]["effects"]
    assert not e["visible"] and e["passes"][0]["parameters"]["speedx"] == 0.6
    assert e["passes"][0]["masks"][0]["active"] and results["stack_cursor"]["follow"]
    assert results["parts"]["components"][0]["name"] == "fixture/0"
    assert results["part_result"]["particle"]["size"] == 2
    assert results["element_library"]["templates"] == []
    assert results["audio_initial"] == results["audio_reverted"]
    assert not results["audio_initial"]["consumers"]
    assert results["audio_attached"] == results["audio_restored"]
    assert results["audio_attach"]["changed"] and results["audio_detach"]["changed"]
    assert results["audio_after"] == results["empty_scripts"]
    active = results["audio_attached"]["consumers"]
    assert len(active)==1 and active[0]["managed"] and active[0]["bands"]==[16]
    assert "buffers.left" in results["audio_script"]["script"]
    assert results["part_graph"] == results["part_unchanged"] == results["part_roundtrip"]
    assert any(p["key"] == "size" and p["value"] == 2 for p in results["part_fields"]["parameters"])
    assert results["part_system"]["addedFiles"] == 1 and results["part_system"]["changed"]
    assert results["part_draft"]["changed"] and results["part_graph"]["file"] != results["part_committed"]["file"]
    for name in ("part_committed", "part_draft"):
        assert results[name]["nodes"][0]["definition"]["maxcount"] == 125
    assert [item["name"] for item in results["templates"]["effects"]] == ["scroll"]
    assert results["templates"]["effects"][0]["parameters"] == [
        dict(name="speedx", label="X speed", value=0.2, min=-2, max=2)]
    assert results["fresh"] == results["still_empty"] == results["replace"]
    assert not results["fresh"]["dirty"] and results["fresh"]["objects"] == 0
    assert results["empty_controls"]["controls"] == {}
    assert results["empty_tex"] == results["removed_tex"] == {"entries": []}
    assert results["empty_render"]["rgbaSha256"] == hashlib.sha256(bytes.fromhex("2468acff") * 64 * 48).hexdigest()
    assert [entry["mode"] for entry in results["blend_modes"]["modes"]] == list(range(33))
    assert results["blend_after"] == results["blend_result"]
    assert results["blend_result"]["blendMode"] == 21 and results["blend_result"]["blendEditable"]
    assert results["blend_default"]["blendMode"] == 0 and not results["blend_default"]["blendBound"]
    added = results["added_image"]
    assert (added["id"], added["name"], added["width"], added["height"]) == (1, "导入图层", 4, 4)
    assert results["more_images"]["name"] == "scene"
    assert results["guide_scene"]["rgbaSha256"] == results["guide_scene_on"]["rgbaSha256"]
    assert results["guide_ui"]["rgbaSha256"] != results["guide_ui_on"]["rgbaSha256"]
    assert results["guide_start"] == results["guide_end"]
    assert results["nudge_right"]["canvasX"] == results["nudge_second"]["canvasX"] == 33
    assert results["nudge_back"]["canvasX"] == 32
    assert results["guide_probe"] == dict(dx=16, dy=0, vertical=48, horizontal=24)
    assert (results["guide_move"]["canvasX"],results["guide_move"]["canvasY"]) == (48,24)
    assert results["restore_guides"] == results["guides_default"]
    assert results["image_state"] == results["still_selected"] == results["effect_state"]
    assert results["image_state"]["id"] == 1
    assert (results["image_state"]["canvasX"], results["image_state"]["canvasY"]) == (32, 24)
    assert results["image_status"] == results["unchanged_image"]
    assert results["image_status"]["dirty"] and results["image_status"]["undoCount"] == 1
    assert results["image_tex"] == results["restored_tex"]
    assert [e["entry"] for e in results["image_tex"]["entries"]] == [added["texture"]]
    for case in ("image_pixels", "restored_pixels", "persisted_pixels"):
        assert results[case]["rgbaSha256"] == png_hash
    assert results["populated_cache"] == results["unchanged_cache"]
    assert results["populated_cache"]["images"] == 1
    assert results["effect_cache"]["images"] == results["effect_cache"]["headers"] == 0
    assert results["effect_cache"]["limitBytes"] == 1024 * 1024
    fx = results["added_effect"]
    assert (fx["id"], fx["index"], fx["name"]) == (1, 0, "scroll")
    assert math.isclose(fx["parameters"]["speedx"], 0.3, abs_tol=1e-6)
    reused = results["reused_effect"]
    assert fx["addedFiles"] == 4 and reused["addedFiles"] == 0 and reused["index"] == 1
    assert reused["parameters"] == {"speedx": 0.2}
    assert len({fx["effectId"], fx["passId"], reused["effectId"], reused["passId"]}) == 4
    assert results["undo_effect"]["undoCount"] == results["redo_image"]["undoCount"] == 1
    assert results["effect_status"]["undoCount"] == results["redo_effect"]["undoCount"] == 2
    assert not results["undo_image"]["dirty"] and results["undo_image"]["objects"] == 0
    assert results["removed_selection"] == results["reset_new"] == {"selected": False}
    assert results["effect_graph"] == results["restored_graph"]
    assert any(e["kind"] == "effect" and e["status"] == "local" for e in results["effect_graph"]["edges"])
    assert not any(e["kind"] == "effect" for e in results["undo_graph"]["edges"])
    assert results["with_effect"] == results["persisted_effect"]
    assert results["created_project"]["title"] == "测试作品"
    assert not results["save_new"]["dirty"] and results["reopen_new"]["objects"] == 1


def check_read_root(exe, work, source):
    # Reuse the CLI fixture as a separate read-only source. Grant read access
    # for this server only and reject even in-root links where supported.
    library = str(source / "authoring/assets")
    calls = [
        request("effect_list", root=library),
        request("scene_new", title="New", width=128, height=72, background="#001122"),
        request("image_import", path=str(source / "scene.png")),
        request("effect_add", id=1, name="scroll", root=library),
        request("component_list",root=library),
        request("effect_mask",id=1,index=0,slot=1,path=str(source / "scene.png")),
        request("component_add",root=library,name="fixture/0"),
        request("recovery_configure", directory=str(source), intervalSeconds=0),
        request("scene_save", output=str(source / "denied.pkg")),
        request("component_list",root=str(source.parent)),
        request("effect_mask",id=1,index=0,slot=1,path=str(source.parent / "outside.png")),
    ]
    try:
        (work / "alias.png").symlink_to(work / "scene.png")
        calls.append(request("image_import", path="alias.png"))
        (work / "alias-assets").symlink_to(work / "authoring/assets", target_is_directory=True)
        calls.append(request("effect_list", root="alias-assets"))
        calls.append(request("effect_add", id=1, name="scroll", root="alias-assets"))
    except (OSError, NotImplementedError):
        pass  # Creating symlinks may require Windows Developer Mode.
    operations = [rpc(1, "initialize", clientInfo=dict(name="read-root", version="1"),
                      capabilities={}, protocolVersion="2025-11-25"),
                  rpc(None, "notifications/initialized")]
    operations.extend(rpc(i + 2, "tools/call", **call) for i, call in enumerate(calls))
    replies = run(exe, "mcp", "--root", str(work), "--read-root", str(source), lines=operations)
    assert [r["result"]["isError"] for r in replies[1:]] == [False] * 7 + [True] * (len(calls) - 7)
    assert not (source / "denied.pkg").exists()


def recovery_requests(exe, work):
    # Seed an independent session. The tested process must open its checkpoint
    # without access to any in-memory state of the original editor.
    fixture = run(exe, "session", lines=[
        request("recovery_configure", directory=str(work), intervalSeconds=0),
        request("scene_new", title="Draft", width=640, height=360, background="#142638"),
        request("text_create", text="Revision 1"),
        request("scene_save", output=str(work/"recovery-original.pkg")),
        request("scene_set", id=1, path="/text", value="Revision 2"),
        request("recovery_save"),
        request("recent_list"),
    ])
    key = fixture[-2]["result"]["key"]
    source = fixture[-1]["result"]["projects"][0]["key"]
    paired = work / "paired"
    paired.mkdir()
    sidecar = paired / "controls.json"
    sidecar.write_text('{"general":{"properties":{"flag":{"type":"bool","value":true}}}}', encoding="utf-8")
    saved = run(exe, "session", lines=[
        request("recovery_configure", directory=str(paired), intervalSeconds=0),
        request("scene_open", input=str(work/"recovery-original.pkg"), project=str(sidecar)),
        request("recent_list"),
    ])[-1]["result"]["projects"][0]
    assert Path(saved["project"]) == sidecar
    return {
        "reject_unconfigured": request("recovery_list"),
        "reject_recovery_interval": request("recovery_configure", directory=".", intervalSeconds=3),
        "configure": request("recovery_configure", directory=".", intervalSeconds=0),
        "video_store": request("recovery_status", type="video"),
        "web_store": request("recovery_status", type="web"),
        "reject_unknown_type": request("recovery_status", type="raw"),
        "points": request("recovery_list"),
        "recovery_check": request("recovery_check", key=key),
        "reject_recovery_traversal": request("recovery_check", key="../"+key),
        "history_projects": request("recent_list"),
        "resume_old": request("recent_open", key=source, discard=True),
        "original_text": request("scene_get", id=1, path="/text"),
        "resume_edit": request("scene_set", id=1, path="/text", value="Keep me"),
        "reject_unsaved_restore": request("recovery_restore", key=key),
        "reject_unsaved_recent": request("recent_open", key=source),
        "reject_recovery_missing": request("recovery_restore", key="a"*32+"-"+"c"*32, discard=True),
        "check_not_lost": request("scene_get", id=1, path="/text"),
        "recovered": request("recovery_restore", key=key, discard=True),
        "recovered_text": request("scene_get", id=1, path="/text"),
        "checkpoint": request("recovery_save"),
        "checkpoint_status": request("recovery_status"),
        "reject_unconfirmed_removal": request("recovery_remove", key=key, confirm=False),
        "remove_point": request("recovery_remove", key=key, confirm=True),
        "reject_removed": request("recovery_check", key=key),
        "forget": request("recent_forget", key=source),
        "empty_recent": request("recent_list"),
        "reject_forgotten": request("recent_open", key=source, discard=True),
        "check_detached": request("scene_get", id=1, path="/text"),
        "pair_store": request("recovery_configure", directory="paired", intervalSeconds=0),
        "pair_open": request("recent_open", key=saved["key"], discard=True),
        "pair_meta": request("recent_list"),
    }


def check_recovery(rows, work):
    assert rows["configure"]["configured"] and not rows["configure"]["error"]
    assert not rows["video_store"]["configured"] and rows["web_store"] == rows["video_store"]
    point, = rows["points"]["checkpoints"]
    assert point["title"] == "Draft" and not point["automatic"] and not point["active"]
    assert len(point.pop("key")) == 65 and point.pop("utcMs") > 0
    assert rows["recovery_check"]["verified"]
    project, = rows["history_projects"]["projects"]
    assert project["available"] and len(project.pop("key")) == 32
    assert Path(project.pop("path")) == work/"recovery-original.pkg"
    assert rows["original_text"]["value"] == "Revision 1"
    assert rows["check_not_lost"]["value"] == "Keep me"
    assert rows["recovered"]["dirty"] and not rows["recovered"]["canUndo"]
    assert rows["check_detached"] == rows["recovered_text"] == {"value": "Revision 2"}
    key = rows["checkpoint"].pop("key")
    assert len(key) == 65 and rows["checkpoint_status"].pop("lastKey") == key
    assert not rows["checkpoint_status"]["pending"] and not rows["checkpoint_status"]["error"]
    assert rows["remove_point"]["removed"] and rows["forget"]["forgotten"]
    assert rows["empty_recent"]["projects"] == [] and (work/"recovery-original.pkg").is_file()
    assert rows["pair_open"]["controls"] == 1
    paired, = rows["pair_meta"]["projects"]
    assert Path(paired.pop("path")) == work/"recovery-original.pkg"
    assert Path(paired.pop("project")) == work/"paired/controls.json"
    assert len(paired.pop("key")) == 32 and paired["available"]


def wallpaper_requests(exe, work, mcp):
    name = "潮汐.mp4"
    for target, color in [(name, "steelblue"), ("swap.mp4", "gold")]:
        subprocess.run([exe.with_name("ffmpeg.exe"), "-loglevel", "error", "-n", "-f", "lavfi", "-i",
                        f"color={color}:s=320x180:d=2:r=25", "-f", "lavfi", "-i", "anullsrc=d=2",
                        "-c:v", "libx264", "-threads", "1", "-c:a", "aac", work/target],
                       stdin=subprocess.DEVNULL, capture_output=True, check=True, timeout=15)
    player = {} if mcp else {"player": str(work / "wallpaper64.exe")}
    (work/"web-seed.bin").write_bytes(b"replace")
    page = '<p>月</p>'
    digest = hashlib.sha256(page.encode()).hexdigest()
    return {
        "scene_guard": request("scene_status"),
        "reject_no_direct": request("wallpaper_status"),
        "direct": request("wallpaper_open", input=name),
        "reject_replace_unsaved": request("wallpaper_open", input=name),
        "reject_stop_unsaved": request("wallpaper_close"),
        "reject_direct_bad": request("wallpaper_open", input="scene.png", discard=True),
        "reject_play_untrusted": request("wallpaper_play", trusted=False, **player),
        "reject_play_player": request("wallpaper_play", trusted=True, **player),
        "reject_wrong_track": request("wallpaper_trim", inMs=0, outMs=1500, audioTrack=1),
        "reject_empty_cut": request("wallpaper_trim", inMs=0, outMs=0),
        "reject_broken_update": request("wallpaper_update", title="a", values={"missing": 4}),
        "reject_cover_ambiguous": request("wallpaper_cover", path="scene.png", remove=True),
        "reject_no_cover": request("wallpaper_preview", view="cover"),
        "direct_intact": request("wallpaper_status"),
        "direct_fields": request("wallpaper_update", title="夜航", description="19", tags=["Blue"],
                                 values={"schemecolor": "0 0 1"}),
        "direct_cover": request("wallpaper_cover", path="scene.png"),
        "cover_frame": request("wallpaper_preview", view="cover", metadataOnly=True),
        "source_frame": request("wallpaper_preview", view="source", timeMs=250, maxEdge=160),
        "direct_cut": request("wallpaper_trim", inMs=400, outMs=1400, audioTrack=-1),
        "direct_frame": request("wallpaper_preview", timeMs=100, output="video.png"),
        "reject_direct_frame": request("wallpaper_preview", timeMs=1000),
        "reject_direct_conflict": request("wallpaper_preview", output="never.png", metadataOnly=True),
        "direct_swap": request("wallpaper_replace", path="swap.mp4"),
        "direct_undo": request("wallpaper_undo"),
        "direct_redo": request("wallpaper_redo"),
        "direct_save": request("wallpaper_save", output="movie-folder"),
        "reject_direct_overwrite": request("wallpaper_save", output="movie-folder"),
        "direct_close": request("wallpaper_close"),
        "direct_reopen": request("wallpaper_open", input="movie-folder"),
        "reject_web_in_video": request("web_files"),
        "direct_done": request("wallpaper_close"),
        "syntax_doc": request("web_syntax", language="html", text="<script>const z = ;</script>", tokens=True),
        "new_web": request("web_new", title="网页"),
        "new_files": request("web_files"),
        "reject_new_web_dirty": request("web_new", title="丢失"),
        "reject_web_video": request("wallpaper_trim", inMs=0, outMs=1000),
        "reject_web_replace_video": request("wallpaper_replace", path="swap.mp4"),
        "reject_web_traversal": request("web_add", path="../bad.js", text="x"),
        "reject_web_ambiguous": request("web_add", path="a.html", input="scene.png", text="a"),
        "reject_web_duplicate": request("web_add", path="index.html", text="a"),
        "web_added": request("web_add", path="pages/a.html", text=page),
        "web_loaded": request("web_source", path="pages/a.html", start=3, length=1),
        "web_changed": request("web_edit", path="pages/a.html", expectedHash=digest, start=3, length=1, text="日"),
        "reject_web_stale": request("web_edit", path="pages/a.html", expectedHash=digest, start=3, length=1, text="云"),
        "web_current": request("web_source", path="pages/a.html"),
        "web_revert": request("wallpaper_undo"),
        "web_new_entry": request("web_entry", path="pages/a.html"),
        "reject_web_remove_entry": request("web_remove", path="pages/a.html", expectedHash=digest),
        "web_entry_restored": request("wallpaper_undo"),
        "web_deleted": request("web_remove", path="pages/a.html", expectedHash=digest),
        "web_image": request("web_add", path="a.png", input="web-seed.bin"),
        "web_replaced": request("web_replace", path="a.png", input="scene.png",
                                expectedHash=hashlib.sha256(b"replace").hexdigest()),
        "web_links": request("web_check"),
        "web_export": request("wallpaper_save", output="web-folder"),
        "reject_no_web_type": request("wallpaper_open", input="web-folder"),
        "web_again": request("wallpaper_open", input="web-folder", type="web"),
        "web_done": request("wallpaper_close"),
        "scene_after_movie": request("scene_status"),
    }


def check_wallpaper(rows, work, png_digest):
    assert rows["syntax_doc"]["diagnostics"] and rows["syntax_doc"]["tokens"]
    assert rows["new_web"]["dirty"] and len(rows["new_files"]["files"]) == 3
    assert rows["web_loaded"]["text"] == "月"
    assert rows["web_current"]["text"] == "<p>日</p>"
    assert rows["web_new_entry"]["file"] == "pages/a.html"
    assert rows["web_links"]["counts"]["local"] == 2
    assert rows["web_links"]["notStaticallyLinked"] == ["a.png"]
    assert rows["web_export"]["files"] == 5
    assert rows["web_again"]["type"] == "web" and not rows["web_again"]["dirty"]
    assert (work/"web-folder/a.png").read_bytes() == (work/"scene.png").read_bytes()
    assert rows["direct"] == rows["direct_intact"]
    assert rows["scene_guard"] == rows["scene_after_movie"]
    assert rows["direct_fields"]["undoCount"] == 1
    assert rows["cover_frame"]["rgbaSha256"] == png_digest
    assert rows["source_frame"]["renderWidth"] == 160
    assert base64.b64decode(rows["source_frame"]["pngBase64"]).startswith(b"\x89PNG")
    assert rows["direct_cut"]["video"]["durationMs"] == 1000
    assert rows["direct_cut"]["video"]["audioTracks"] == 0
    assert rows["direct_cut"]["video"] == rows["direct_undo"]["video"]
    assert rows["direct_swap"]["video"] == rows["direct_redo"]["video"] == rows["direct_reopen"]["video"]
    assert rows["direct_reopen"]["title"] == "夜航"
    assert rows["direct_reopen"]["properties"]["schemecolor"]["value"] == "0 0 1"
    assert rows["direct_save"]["files"] == 3
    assert (work/"movie-folder/潮汐.mp4").read_bytes() == (work/"swap.mp4").read_bytes()
    assert (work/"movie-folder/preview.png").read_bytes() == (work/"scene.png").read_bytes()
    assert (work/"video.png").read_bytes().startswith(b"\x89PNG")
    assert not (work/"never.png").exists()


def check_catalog(advertised, calls, server=None):
    tools = {t["name"]: t for t in advertised}
    assert len(advertised) == len(tools) == 172
    for name, tool in tools.items():
        if name.startswith(("recovery_", "recent_")):
            assert tool["inputSchema"]["properties"]["type"] == {
                "type": "string", "enum": ["scene", "video", "web"], "default": "scene"}
    assert set(tools) == {c["name"] for c in calls}
    assert tools.pop("native_check")["inputSchema"]["required"]==["player"]
    play = tools.pop("wallpaper_play")["inputSchema"]
    assert play["required"] == ["trusted", "player"]
    spectrum = tools.pop("native_spectrum")["inputSchema"]
    assert spectrum["required"]==["listen","player"]
    assert spectrum["properties"]["bands"]["enum"]==[16,32,64]
    seek = tools.pop("timeline_seek")["inputSchema"]
    assert seek["required"]==["id", "path", "frame", "trusted", "player"]
    watch = tools.pop("script_watch")["inputSchema"]
    assert watch["required"]==["id", "path", "expressions", "trusted", "player"]
    cli = tools.pop("native_start")["inputSchema"]
    assert cli["required"] == ["player"] and not cli["additionalProperties"]
    assert set(cli["properties"]) == {"width", "height", "player", "interactive"}
    focus = tools["native_focus"]["inputSchema"]
    assert not focus["properties"] and not focus["required"] and not focus["additionalProperties"]
    frame = tools["native_frame"]["inputSchema"]["properties"]
    assert set(frame) == {"timeoutMs", "metadataOnly", "output"}
    for spec, bounds in [(cli["properties"]["width"], (320, 1920, 640)),
                         (cli["properties"]["height"], (180, 1080, 360)),
                         (frame["timeoutMs"], (100, 30000, 10000))]:
        assert spec["type"] == "integer"
        assert (spec["minimum"], spec["maximum"], spec["default"]) == bounds
    if server is not None:
        remote = {t["name"]: t for t in server}
        assert len(server) == len(remote) == len(advertised)
        assert not remote.pop("native_check")["inputSchema"]["properties"]
        play_api = remote.pop("wallpaper_play")["inputSchema"]
        assert play_api["required"] == ["trusted"]
        assert play_api["properties"] == {k: v for k, v in play["properties"].items() if k != "player"}
        spectrum_api = remote.pop("native_spectrum")["inputSchema"]
        assert spectrum_api["required"]==["listen"]
        assert spectrum_api["properties"]=={k:v for k,v in spectrum["properties"].items() if k!="player"}
        seek_api = remote.pop("timeline_seek")["inputSchema"]
        assert seek_api["required"]==seek["required"][:-1]
        assert seek_api["properties"]=={k:v for k,v in seek["properties"].items() if k!="player"}
        watch_api = remote.pop("script_watch")["inputSchema"]
        assert watch_api["required"]==watch["required"][:-1]
        assert watch_api["properties"]=={k:v for k,v in watch["properties"].items() if k!="player"}
        mcp = remote.pop("native_start")["inputSchema"]
        assert remote == tools
        assert not mcp["required"] and not mcp["additionalProperties"]
        assert mcp["properties"] == {key: cli["properties"][key] for key in ("width", "height", "interactive")}


def exercise(exe, root, mcp):
    work = root / ("协议" if mcp else "命令")
    files = work / "start" / "files"
    files.mkdir(parents=True)
    raw = {"general": {"orthogonalprojection": {"width": 4, "height": 4}},
           "objects": [{"id": 7, "name": "云", "visible": True, "image": "model.json",
                        "size": "2 2", "origin": "1 0 0", "parent": 8},
                       {"id": 8, "origin": "1 3 0"}, {"id": 9, "image": "missing.json"}]}
    rgba = bytes.fromhex("ff0000ff00ff00ff0000ff80ffffff00")
    tex = (b"TEXV0005\0TEXI0001\0" + struct.pack("<7I", 0, 0, 2, 2, 2, 2, 0)
           + b"TEXB0003\0" + struct.pack("<Ii6I", 1, -1, 1, 2, 2, 0, 0, len(rgba)) + rgba)
    entry = "materials/test.tex"
    (files / "materials").mkdir()
    (files / entry).write_bytes(tex)
    (files / "model.json").write_text('{"material":"pass.json"}')
    (files / "pass.json").write_text('{"passes":[{"textures":["test"]}]}')
    (files / "scene.json").write_bytes(json.dumps(raw).encode())
    (work / "project.json").write_text('{"general":{"properties":{"switch":{"type":"bool","value":true}}}}')
    (files.parent / "wpe-package.json").write_text(json.dumps({
        "format": "wpe-pkg-1", "version": "PKGV0021", "entries": ["scene.json", "model.json", "pass.json", entry]}))
    calls = [
        request("pkg_pack", input="start", output="original.pkg"),
        request("pkg_list", input="original.pkg"),
        request("pkg_extract", input="original.pkg", entry="scene.json", output="copy.json"),
        request("pkg_unpack", input="original.pkg", output="unpacked"),
        request("scene_open", input="original.pkg"),
        request("scene_status"), request("scene_tree"), request("scene_resources", id=7),
        request("scene_controls"),
        request("scene_bind", id=7, path="/visible", user="switch"),
        request("scene_bindings"), request("scene_set", id=7, path="/visible", value=False),
        request("scene_undo"), request("scene_redo"),
        request("scene_get", id=7, path="/visible"),
        request("scene_close"),  # dirty
        request("scene_set", id=7, path="/visible", value="invalid"),
        request("scene_open", input="missing.pkg", discard=True),
        request("scene_save", output="original.pkg"),  # cannot overwrite
        request("scene_status"),
        request("scene_save", output="after.pkg"),
        request("scene_close"),
        request("scene_open", input="after.pkg"), request("scene_get", id=7, path="/visible"),
        request("scene_set", id=7, path="/id", value=22),
        request("scene_open", input="unpacked"), request("scene_status"),
        request("scene_get", id=7, unexpected=False), request("scene_close"),
        request("scene_open", input="original.pkg"), request("tex_list"),
        request("tex_info", entry=entry), request("cache_status"),
        request("tex_preview", entry=entry), request("layer_preview", id=7, metadataOnly=True),
        request("scene_preview", output="scene.png"), request("cache_status"),
        request("cache_set", limitMiB=0), request("cache_clear"),
        request("tex_preview", entry=entry, frame=2), request("scene_preview", output="scene.png"),
        request("cache_set", limitMiB=99999999999), request("scene_status"),
        request("scene_set", id=7, path="/visible", value=False), request("scene_preview", metadataOnly=True),
        request("scene_undo"), request("scene_preview", metadataOnly=True),
        request("scene_redo"), request("scene_preview", metadataOnly=True),
        request("scene_preview", output="scene.png", metadataOnly=True),
        request("ui_preview", layout="classic", theme="light", width=840, height=550, output="view.png"),
        request("ui_preview", layout="studio", theme="system", metadataOnly=True),
        request("ui_preview", layout="invalid"),
        request("ui_preview", width=10),
        request("scene_status"),
    ]
    editor = editor_requests(work, files, raw, mcp)
    editor.update(authoring_requests(work))
    editor.update(rig_requests(work))
    editor.update(recovery_requests(exe, work))
    editor.update(wallpaper_requests(exe, work, mcp))
    calls.extend(editor.values())
    advertised = run(exe, "tools")[0]["tools"]
    check_catalog(advertised, calls)
    before = Path.cwd()
    try:
        os.chdir(work)
        if mcp:
            operations = [rpc(0, "tools/list"),
                          rpc(1, "initialize", clientInfo=dict(name="check", version="1"),
                              capabilities={}, protocolVersion="2025-11-25"),
                          rpc(None, "notifications/initialized"), rpc(2, "tools/list"),
                          rpc(3, "ping"), rpc(4, "unknown")]
            # The preceding CLI run produced valid inputs outside this MCP root.
            limited = [request("wallpaper_open", input="../命令/movie-folder"),
                       request("recovery_configure", directory="..", intervalSeconds=5),
                       request("rig_list", root=".."),
                       request("image_import", path="../命令/scene.png"),
                       request("effect_list", root="../命令/authoring/assets"),
                       request("effect_add", id=7, name="scroll", root="../命令/authoring/assets"),
                       request("font_check",root="../outside"),
                       request("camera_path_get",root="../outside"),
                       request("pkg_list", input="../outside.pkg"),
                       request("scene_preview", output="../outside.png"),
                       request("native_frame", output="../outside-native.png", timeoutMs=100),
                       request("scene_save", output="../outside.pkg"),
                       request("project_export", output="../outside-project"),
                       request("asset_list", id=12, root=".."),
                       request("asset_extract", id=7, output="../outside-assets"),
                       request("asset_extract", id=12, root="..", output="denied-assets"),
                       request("pkg_pack", input="start", output="../outside.pkg")]
            operations += [rpc(i + 5, "tools/call", **call) for i, call in enumerate(calls + limited)]
            replies = run(exe, "mcp", "--root", str(work), lines=operations)
            assert [r["id"] for r in replies] == list(range(len(operations) - 1))
            assert replies[0]["error"]["code"] == -32002
            assert replies[1]["result"]["protocolVersion"] == "2025-11-25"
            check_catalog(advertised, calls, replies[2]["result"]["tools"])
            assert replies[3]["result"] == {} and replies[4]["error"]["code"] == -32601
            assert all(r["result"]["isError"] for r in replies[-len(limited):])
            assert not (root / "outside.pkg").exists()
            assert not (root / "outside-project").exists()
            assert not (root / "outside.png").exists()
            assert not (root / "outside-native.png").exists()
            assert not (root / "outside-assets").exists()
            assert not (work / "denied-assets").exists()
            check_read_root(exe, work, root / "命令")
            results, errors = [], []
            for r in replies[5:-len(limited)]:
                body = r["result"]
                errors.append(body["content"][0]["text"] if body["isError"] else "")
                val = None if body["isError"] else body["structuredContent"]
                if val is not None:
                    assert json.loads(body["content"][0]["text"]) == val
                    if len(body["content"]) == 2:
                        image = body["content"][1]
                        assert image["type"] == "image" and image["mimeType"] == "image/png"
                        val["pngBase64"] = image["data"]
                results.append(val)
            for flags in (["--player", "wallpaper64.exe"],
                          ["--player", str(work / "original.pkg")],
                          ["--player", str(work / "absent" / "wallpaper32.exe")],
                          ["--player", "one", "--player", "two"]):
                rejected = subprocess.run([exe, "mcp", "--root", str(work), *flags],
                                          input=b"", capture_output=True, timeout=10)
                assert rejected.returncode == 1 and not rejected.stdout and rejected.stderr, flags
        else:
            replies = run(exe, "session", lines=calls)
            results = [r.get("result") for r in replies]
            errors = [r.get("error", "") for r in replies]
            assert run(exe, "--open", "original.pkg", "scene_tree")[0] == results[6]
            assert run(exe, "run", "-", lines=[[calls[4], calls[5]]]) == results[4:6]
            assert run(exe, "--open", "original.pkg", "scene_get", '{"id":7,"path":"/name"}') == [{"value": "云"}]
        assert len(results) == len(calls)
        edits = dict(zip(editor, results[-len(editor):]))
        check_editor(edits, work, files, entry)
        check_authoring(edits, results[35]["rgbaSha256"])
        check_recovery(edits, work)
        check_wallpaper(edits, work, results[35]["rgbaSha256"])
        check_native(edits, dict(zip(editor, errors[-len(editor):])), work, mcp)
        results = results[:-len(editor)]
        assert [i for i, v in enumerate(results) if v is None] == [15, 16, 17, 18, 24, 27, 39, 40, 41, 49, 52, 53]
        assert results[50]["layout"] == "classic" and results[50]["resolvedTheme"] == "light"
        assert (work / "view.png").read_bytes().startswith(b"\x89PNG")
        assert results[51]["layout"] == "studio" and results[51]["resolvedTheme"] in ("dark", "light")
        assert results[54] == results[47]
        assert results[30]["entries"] == [{"entry": entry, "bytes": len(tex)}]
        assert results[31]["codec"] == "RGBA8" and results[32]["images"] == 0
        assert results[33]["rgbaSha256"] == results[34]["rgbaSha256"] == hashlib.sha256(rgba).hexdigest()
        assert base64.b64decode(results[33]["pngBase64"]).startswith(b"\x89PNG")
        assert (work / "scene.png").read_bytes().startswith(b"\x89PNG")
        assert results[35]["issues"][0]["code"] == "resource-error" and results[35]["failed"] == 1
        assert results[35]["issues"][0]["severity"] == "error" and results[35]["issueSummary"]["errors"] == 1
        # Lower-left scene origin, parent translation, top-left TEX rows and transparent padding.
        canvas = bytes(4) + rgba[:8] + bytes(8) + rgba[8:12] + bytes(40)
        assert results[35]["rgbaSha256"] == results[46]["rgbaSha256"] == hashlib.sha256(canvas).hexdigest()
        assert results[36]["hits"] == 2 and results[36]["usedBytes"] == 16
        assert results[37]["evictions"] == 1 and results[38]["headers"] == 0
        assert results[42] == results[29]
        assert results[44] == results[48] and results[44]["rgbaSha256"] == hashlib.sha256(bytes(64)).hexdigest()
        assert results[11] == results[13] == results[19] and results[11]["dirty"]
        assert results[12]["canRedo"] and results[12]["undoCount"] == 1
        assert results[14] == results[23] == {"value": {"value": False, "user": "switch"}}
        assert not results[26]["hasProject"] and not results[26]["dirty"]
        assert json.loads((work / "copy.json").read_bytes()) == raw
        assert (work / "unpacked/files/scene.json").read_bytes() == (files / "scene.json").read_bytes()
        return (results, edits, (work / "after.pkg").read_bytes(), (work / "edited.pkg").read_bytes(),
                (work / "created.pkg").read_bytes())
    finally:
        os.chdir(before)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        cli = exercise(executable, root, False)
        server = exercise(executable, root, True)
        assert cli == server
        print("CLI and MCP matched for every tool, failure recovery and saved bytes.")
