"""Verify inert SceneScript edits and optionally play original test markers in the selected engine."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import hashlib
import json
import os
from pathlib import Path
import tempfile
import time
from probe_structure import SCENE, index, member_span, require, same_bytes, take
from verify_canvas import Pair, read_scene, identical
from verify_component_pixels import capture
from verify_live import Session


def fields(data, path=()):
    if isinstance(data, list):
        for i, child in enumerate(data):
            yield from fields(child, (*path, i))
    if isinstance(data, dict):
        if isinstance(data.get("script"), str):
            yield path, data
        for key, child in data.items():
            yield from fields(child, (*path, key))


def pointer(parts):
    return "/" + "/".join(str(x).replace("~", "~0").replace("/", "~1") for x in parts)


def boundaries(data, path):
    text = data.decode()
    a = len(text) - len(text.lstrip("\ufeff \t\n\r"))
    for key in path:
        a, b = member_span(text, a, key)
    return text[:a], text[b:]


def check_output(source, saved, expected, path):
    with source.open("rb") as a, saved.open("rb") as b:
        va, ba, ea = index(a, source.stat().st_size)
        vb, bb, eb = index(b, saved.stat().st_size)
        require((va, ba, list(ea)) == (vb, bb, list(eb)), "changed package order")
        for key, (pa, na) in ea.items():
            pb, nb = eb[key]
            a.seek(ba + pa)
            b.seek(bb + pb)
            if key == SCENE:
                original, edited = take(a, na), take(b, nb)
                require(json.loads(edited) == expected, "unexpected scene edit")
                require(boundaries(original, path) == boundaries(edited, path), "unrelated bytes changed")
            else:
                require(na == nb, "asset size changed")
                same_bytes(a, b, na)
    return len(ea)-1


def offline(args):
    paths = sorted(args.source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 packages")
    totals = Counter()
    seen = {}
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api = Pair(stack, args.exe, tmp, args.source, args.assets.parent)
        installation = str(args.assets.parent)
        for prefix, expected in [("engine.fra", "frametime"), ("thisLayer.ori", "origin"),
                                 ("input.cursorW", "cursorWorldPosition")]:
            items = api("script_complete", installation=installation, prefix=prefix)
            require(items["engine"] and expected in {i["name"] for i in items["items"]}, "missing installed API")
        for row in api("script_templates", installation=installation)["templates"]:
            require(api("script_check", source=row["source"])["ok"], "invalid template")
            totals["templates"] += int(row["engine"])
        for n, file in enumerate(paths, 1):
            before = file.stat()
            scene = read_scene(file)[0]
            api("scene_open", input=str(file), discard=True)
            results = api("script_list")
            scripts = {(o["id"], o["path"]): o for o in results["scripts"]}
            expected = list(fields(scene))
            require(len(expected) == results["count"] == len(scripts), "script discovery")
            candidates = []
            for path, field in expected:
                layer = scene["objects"][path[1]]
                params = dict(id=layer["id"], path=pointer(path[2:]))
                code = field["script"]
                sha = hashlib.sha256(code.encode()).hexdigest()
                item = scripts[(layer["id"], params["path"])]
                data = api("script_get", **params)
                require(item["sha256"] == data["sha256"] == sha and data["script"] == code, "source mismatch")
                require(field["value"] == data["fallback"] and data.get("user") == field.get("user") and
                        data.get("scriptproperties") == field.get("scriptproperties") and
                        data["animation"] == ("animation" in field), "metadata mismatch")
                if sha not in seen:
                    report = api("script_check", source=code)
                    require(report["sha256"] == sha and not report["truncated"], "analysis mismatch")
                    seen[sha] = report
                report = seen[sha]
                totals["attachments"] += 1
                totals["animated"] += int("animation" in field)
                totals["withInputs"] += int("scriptproperties" in field)
                totals["bound"] += int("user" in field)
                if report["ok"]:
                    candidates.append((params, path, field, sha))
                else:
                    totals["diagnostics"] += 1
                    require(n == 28 and layer["id"] == 108 and params["path"] == "/visible" and
                            report["diagnostics"][0]["code"] == "duplicate-export", "unexpected source diagnostic")
            require(not api("scene_status")["dirty"], "inspection changed the document")
            if n == 24:
                s = api("script_complete", prefix="scriptProperties.x", id=4995, path="/origin")
                require(s["items"][0]["name"] == "x", "S24 group input")
            relock = None
            if len(scene["objects"]) == 1 and scene["objects"][0].get("locktransforms") is True:
                relock = scene["objects"][0]["id"]
                api("script_edit", id=relock, path="/origin", source="export function init(v){return v;}", fail=True)
                api("layer_lock", id=relock, locked=False)
                totals["relocked"] += 1
            for params, path, field, sha in candidates:
                if api("script_targets", id=params["id"])["locked"]:
                    continue
                previous = field["script"]
                code = previous + "\n// WPE test: 天空\n"
                patch = (*path, "script")
                break
            else:
                # For packages without existing scripts, wrap one explicit scalar.
                for i, layer in enumerate(scene["objects"]):
                    available = api("script_targets", id=layer["id"])
                    valid = [t for t in available["targets"] if not t["implicit"] and not t["attached"]
                             and t["path"].count("/") == 1]
                    if available["locked"] or not valid:
                        continue
                    key = valid[0]["path"][1:]
                    params = dict(id=layer["id"], path="/"+key)
                    patch = ("objects", i, key)
                    previous = None
                    code = "export function update(value) { return value; }\n"
                    if not isinstance(layer[key], dict):
                        layer[key] = {"value": layer[key]}
                    field = layer[key]
                    sha = hashlib.sha256(b"").hexdigest()
                    totals["added"] += 1
                    break
                else:
                    raise RuntimeError("no editable test target")
            field["script"] = code
            result = api("script_edit", **params, source=code, expectedHash=sha)
            require(result["changed"] and result["undoCount"] == 1 + int(relock is not None), "missing script command")
            api("scene_undo")
            api("script_edit", **params, source="export function broken(", fail=True)
            require(api("script_get", **params).get("script") == previous, "source not restored")
            api("scene_redo")
            require(api("script_get", **params)["script"] == code, "redo")
            if relock is not None:
                api("layer_lock", id=relock, locked=True)
            api("scene_save", output="edited.pkg")
            cli, mcp = (folder/"edited.pkg" for folder in (api.cli_root, api.mcp_root))
            identical(cli, mcp)
            totals["preservedAssets"] += check_output(file, cli, scene, patch)
            api("scene_open", input="edited.pkg")
            require(api("script_get", **params)["script"] == code, "reopened script mismatch")
            api("scene_close")
            cli.unlink()
            mcp.unlink()
            require(before.st_mtime_ns == file.stat().st_mtime_ns and before.st_size == file.stat().st_size, "source changed")
            totals["scenes"] += 1
            print(f"S{n:02d}: {len(expected)} scripts", flush=True)
    totals["unique"] = len(seen)
    require(totals["attachments"] == 1205 and totals["unique"] == 156, "unexpected sample set")
    return dict(totals)


def live(args):
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    results = []
    for mcp in (False, True):
        with ExitStack() as stack:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory())) / "test"
            api = Session(stack, args.exe, args.player, args.assets, root, mcp)
            api("scene_new", title="Script markers", width=640, height=360, background="#000000")
            layer = api("solid_create", width=48, height=48, color="#ff0000")["id"]
            api("canvas_transform", id=layer, x=90, y=180)
            api("script_edit", id=layer, path="/origin",
                source="export function update(v) { return new Vec3(210, 180, 0); }")
            api("script_edit", id=layer, path="/color",
                source="export function update(v) { return new Vec3(0, 1, 0); }")
            samples = []
            points = [90, 210, 510]
            for k in range(3):
                if k == 1:
                    api("script_edit", id=layer, path="/origin",
                        source="export function update(v) { return new Vec3(510, 180, 0); }")
                if k == 2:
                    api("script_edit", id=layer, path="/origin", source=None)
                    api("script_edit", id=layer, path="/color", source=None)
                api("project_export", output=f"case{k}", preview=False)
                api("scene_open", input=f"case{k}", discard=True)
                expected = [(0, 0, 0)] * 3
                expected[(k+1) % 3] = (0, 255, 0) if k < 2 else (255, 0, 0)
                try:
                    api("native_start", width=640, height=360)
                    frames = []
                    start = time.monotonic()
                    while len(frames) < 3:
                        im = capture(api)
                        actual = [im.getpixel((x, 180)) for x in points]
                        if actual == expected:
                            frames.append(actual)
                        else:
                            frames.clear()
                        require(time.monotonic()-start < 7, "unexpected marker output " + str(actual))
                    samples.append(frames)
                finally:
                    api("native_stop")
            results.append(dict(mcp=mcp, samples=samples))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "assets", "report", "source", "player"):
        parser.add_argument("--"+key, type=Path, required=key not in ("source", "player"))
    args = parser.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe = args.exe.resolve(strict=True)
    args.assets = args.assets.resolve(strict=True)
    report = args.report.resolve()
    require(args.player or args.source, "specify a player or a sample directory")
    require(report.suffix == ".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.assets.parent) and
            (not args.source or not report.is_relative_to(args.source.resolve())), "choose a separate report")
    result = live(args) if args.player else offline(args)
    report.write_text(json.dumps(result, indent=2)+"\n", encoding="utf8")
    print(result)
