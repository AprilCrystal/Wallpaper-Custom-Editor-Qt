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


def request(name, **args):
    return {"name": name, "arguments": args}


def rpc(i, method, **params):
    msg = {"jsonrpc": "2.0", "method": method, "params": params}
    if i is not None:
        msg["id"] = i
    return msg


SCRIPT = "return input.cursorWorldPosition;"
CAPTION = '云层 "A"\n第二行'


def editor_requests(work, files, raw):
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
    return {
        "open": request("scene_open", input="editor", discard=True),
        "initial": request("canvas_state"),
        "hit": request("canvas_select", x=1.5, y=0.5),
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
    }


def check_editor(results, work, files, entry):
    for case, value in results.items():
        assert (value is None) == case.startswith("reject_"), (case, value)
    for case in ("initial", "transparent", "unselect", "cleared", "reset"):
        assert results[case] == {"selected": False}, case
    assert results["hit"] == results["select"] == results["unchanged"]
    assert results["clean"] == results["open"]

    def state(case, layer, x, y, cx, cy, sx=1, sy=1, degrees=0):
        item = results[case]
        assert item["selected"] is True and item["id"] == layer and "text" not in item
        for key, expected in dict(x=x, y=y, canvasX=cx, canvasY=cy, scaleX=sx, scaleY=sy,
                                  rotation=degrees).items():
            assert math.isclose(item[key], expected, abs_tol=1e-6), (case, key, item)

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
    (work / "project.json").write_text('{"general":{"properties":{"switch":{"type":"bool"}}}}')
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
    editor = editor_requests(work, files, raw)
    calls.extend(editor.values())
    advertised = run(exe, "tools")[0]["tools"]
    assert {t["name"] for t in advertised} == {c["name"] for c in calls}
    before = Path.cwd()
    try:
        os.chdir(work)
        if mcp:
            operations = [rpc(0, "tools/list"),
                          rpc(1, "initialize", clientInfo=dict(name="check", version="1"),
                              capabilities={}, protocolVersion="2025-11-25"),
                          rpc(None, "notifications/initialized"), rpc(2, "tools/list"),
                          rpc(3, "ping"), rpc(4, "unknown")]
            limited = [request("pkg_list", input="../outside.pkg"),
                       request("scene_preview", output="../outside.png"),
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
            assert replies[2]["result"]["tools"] == advertised
            assert replies[3]["result"] == {} and replies[4]["error"]["code"] == -32601
            assert all(r["result"]["isError"] for r in replies[-len(limited):])
            assert not (root / "outside.pkg").exists()
            assert not (root / "outside-project").exists()
            assert not (root / "outside.png").exists()
            assert not (root / "outside-assets").exists()
            assert not (work / "denied-assets").exists()
            results = []
            for r in replies[5:-len(limited)]:
                body = r["result"]
                val = None if body["isError"] else body["structuredContent"]
                if val is not None:
                    assert json.loads(body["content"][0]["text"]) == val
                    if len(body["content"]) == 2:
                        image = body["content"][1]
                        assert image["type"] == "image" and image["mimeType"] == "image/png"
                        val["pngBase64"] = image["data"]
                results.append(val)
        else:
            results = [r.get("result") for r in run(exe, "session", lines=calls)]
            assert run(exe, "--open", "original.pkg", "scene_tree")[0] == results[6]
            assert run(exe, "run", "-", lines=[[calls[4], calls[5]]]) == results[4:6]
            assert run(exe, "--open", "original.pkg", "scene_get", '{"id":7,"path":"/name"}') == [{"value": "云"}]
        assert len(results) == len(calls)
        edits = dict(zip(editor, results[-len(editor):]))
        check_editor(edits, work, files, entry)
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
        return results, edits, (work / "after.pkg").read_bytes(), (work / "edited.pkg").read_bytes()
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
