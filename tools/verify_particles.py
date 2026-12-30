"""Compare particle authoring via CLI/MCP and verify exported native particles on Windows."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
from copy import deepcopy
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
from statistics import median
import tempfile
import time

from PIL import ImageChops

from probe_structure import SCENE, index, same_bytes, take, require
from verify_canvas import Pair, identical, read_scene
from verify_component_pixels import capture
from verify_live import Session
from verify_timeline import outside


def definitions(pkg):
    with pkg.open("rb") as f:
        _, base, table = index(f, pkg.stat().st_size)
        result = {}
        for name, (offset, size) in table.items():
            if name.startswith("particles/") and name.endswith(".json"):
                f.seek(base+offset)
                result[name] = take(f, size)
        return result


def unchanged(source, saved, expected, paths, new_files):
    with source.open("rb") as f, saved.open("rb") as g:
        v1, a, items = index(f, source.stat().st_size)
        v2, b, result = index(g, saved.stat().st_size)
        require(v1 == v2 and list(result)[:len(items)] == list(items), "archive layout changed")
        require(set(result)-set(items) == new_files, "leaked temporary files")
        for key, (offset, size) in items.items():
            pos, count = result[key]
            f.seek(a+offset)
            g.seek(b+pos)
            if key == SCENE:
                old, new = take(f, size), take(g, count)
                require(json.loads(new) == expected, "foreign field or binding changed")
                if paths:
                    require(outside(old, paths) == outside(new, paths), "unexpected byte changes in scene")
            else:
                require(size == count, "asset length")
                same_bytes(f, g, count)
    return len(items)-1


def set_value(section, index=None, node="", **values):
    cmd = dict(section=section, op="set", node=node, values=values)
    if index is not None:
        cmd["index"] = index
    return cmd


def graph(info, data, first, expected=None):
    rows = {n["node"]: n for n in info["nodes"]}
    seen = set()
    require(first == info["file"] and len(rows) == len(info["nodes"]), "particle graph root")

    def walk(path, file):
        item = rows[path]
        seen.add(path)
        require(item["file"] == file and item["source"] == "package", "reference resolved outside project")
        require(sha256(data[file]).hexdigest() == item["hash"], "unexpected definition hash")
        p = json.loads(data[file])
        require(p == item["definition"], "definition changed on read")
        if expected is not None:
            target = deepcopy(expected[path])
            for i, child in enumerate(target.get("children") or []):
                child["name"] = p["children"][i]["name"]
            require(p == target, "particle edit changed other settings")
        for i, child in enumerate(p.get("children") or []):
            walk(f"{path}/{i}" if path else str(i), child["name"])
    walk("", first)
    require(seen == set(rows), "unreachable particle node")
    return rows


def catalog(api, assets):
    root = str(assets)
    lib = api("particle_templates", root=root)["templates"]
    kinds = Counter()
    for item in lib:
        kinds[item["section"]] += 1
        path = (assets/item["source"]).resolve()
        require(path.is_relative_to(assets), "template path")
        rows = json.loads(path.read_bytes())[item["section"]]
        match = next(r for r in rows if r.get("name") == item["name"])
        require(item["data"] == {k: v for k, v in match.items() if k != "id"}, "modified template")
    require(set(kinds) == {"emitter", "initializer", "operator", "renderer"}, "incomplete template library")
    require("particle-basic" in {i["name"] for i in api("component_list", root=root)["components"]},
            "base system unavailable")
    return dict(kinds)


def batch(api, args, info, rows, total):
    wanted = {}
    steps = []
    for idx, (address, item) in enumerate(rows.items()):
        target = deepcopy(item["definition"])
        # Different sibling paths deliberately get distinct values.
        count = 100 + idx
        if target["maxcount"] == count:
            count += 1024
        target["maxcount"] = count
        steps.append(set_value("system", node=address, maxcount=count))
        amount = 50+idx
        target["emitter"][0]["rate"] = amount
        steps.append(set_value("emitter", 0, address, rate=amount))
        wanted[address] = target
    marker = api("scene_status")
    draft = api("particle_get", steps=steps, **args)
    require(draft["changed"] and api("scene_status") == marker, "preview wrote to scene")
    require({i["node"]: i["definition"] for i in draft["nodes"]} == wanted, "incorrect draft")
    api("particle_edit", **args, steps=steps+[set_value("emitter", 0, rate=-1)], fail=True)
    require(api("scene_status") == marker, "invalid edit affected history")
    applied = api("particle_edit", **args, steps=steps, expected=info["signature"])
    require(applied["changed"] and api("scene_status")["undoCount"] == marker["undoCount"]+1, "edit not atomic")
    api("particle_edit", **args, steps=steps, expected=info["signature"], fail=True)
    after = api("particle_get", **args)
    require(after["file"] == applied["file"] and after["particleCheck"]["ready"], "new definition not resolved")
    api("scene_undo")
    require(api("particle_get", **args) == info, "undo mismatch")
    api("scene_redo")
    require(api("particle_get", **args) == after, "redo mismatch")
    require(not api("particle_edit", **args, steps=steps)["changed"], "duplicate edits changed layer")
    total["layers"] += 1
    total["nodes"] += len(rows)
    total["subsystems"] += len(rows)-1
    return after, wanted


def offline(args):
    paths = sorted(args.source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 samples")
    total = Counter()
    with ExitStack() as stack:
        work = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api = Pair(stack, args.exe, work, args.source, args.assets)
        root = str(args.assets)
        kinds = catalog(api, args.assets)
        for n, path in enumerate(paths, 1):
            stamp = path.stat()
            original = definitions(path)
            scene = read_scene(path)[0]
            api("scene_open", input=str(path), discard=True)
            layers = [(i, o) for i, o in enumerate(scene["objects"]) if "particle" in o]
            total["sourceLayers"] += len(layers)
            total["sourceScenes"] += bool(layers)
            edits, made, changes = [], set(), {}
            created = not layers
            if created:
                added = api("component_add", root=root, name="particle-basic")
                layer = api("scene_get", id=added["id"])["value"]
                layers.append((len(scene["objects"]), layer))
                scene["objects"].append(layer)
                marker = layer["particle"]
                if marker not in original:
                    made.add(marker)
                    original[marker] = (args.assets/marker).read_bytes()
                total["newLayers"] += 1
            for i, layer in layers:
                query = dict(id=layer["id"], root=root)
                info = api("particle_get", **query)
                locked = info["locked"]
                if locked:
                    api("particle_edit", **query, steps=[set_value("system", maxcount=1)], fail=True)
                    api("layer_lock", id=layer["id"], locked=False)
                    info = api("particle_get", **query)
                    total["locked"] += 1
                require(info["instance"] == (layer.get("instanceoverride") or {}), "lost override")
                rows = graph(info, original, layer["particle"])
                after, wanted = batch(api, query, info, rows, total)
                layer["particle"] = after["file"]
                if locked:
                    api("layer_lock", id=layer["id"], locked=True)
                edits.append(("objects", i, "particle"))
                for item in after["nodes"]:
                    if item["file"] not in original:
                        made.add(item["file"])
                changes[layer["id"]] = (after["file"], wanted)
            require(api("asset_check", root=root)["particleCheck"]["ready"], "preflight")
            name = f"sample{n}.pkg"
            api("scene_save", output=name)
            cli, mcp = api.cli_root/name, api.mcp_root/name
            identical(cli, mcp)
            total["preservedAssets"] += unchanged(path, cli, scene, [] if created else edits, made)
            saved = definitions(cli)
            api("scene_open", input=name)
            for id_, (first, wanted) in changes.items():
                info = api("particle_get", root=root, id=id_)
                require(info["particleCheck"]["ready"], "missing after reopen")
                graph(info, saved, first, wanted)
            api("scene_close")
            cli.unlink()
            mcp.unlink()
            require((stamp.st_size, stamp.st_mtime_ns) == (path.stat().st_size, path.stat().st_mtime_ns), "source changed")
            print(f"S{n:02d}: {len(changes)} layers, {len(made)} separate resources", flush=True)
            total["scenes"] += 1
            total["addedFiles"] += len(made)
    require((total["sourceLayers"], total["sourceScenes"], total["nodes"]-total["newLayers"]) == (119, 27, 284),
            "particle corpus changed")
    return dict(catalog=kinds, **total)


def write_scene(api, assets, mode):
    api("scene_new", title="Particle checks", width=640, height=360, background="#000000", discard=True)
    root = str(assets)
    ident = api("component_add", root=root, name="particle-basic")["id"]
    q = dict(id=ident, root=root)
    initial = api("particle_get", **q)
    require(initial["particleCheck"]["ready"] and len(initial["nodes"]) == 1, "base particle asset")
    data = initial["nodes"][0]["definition"]
    require(data["material"] == "materials/particle/halo.json" and not data.get("renderer") and
            [v["name"] for v in data["operator"]] == ["movement", "alphafade"] and
            [v["name"] for v in data["emitter"]] == ["sphererandom"], "unexpected installed particle example")
    steps = [
        set_value("system", maxcount=120, starttime=0),
        set_value("controlpoint", 1, offset="96 42 0"),
        set_value("emitter", 0, distancemin=0, distancemax=0, rate=80 if mode == "motion" else 12,
                  controlpoint=1, duration=2.5 if mode == "motion" else 0),
        dict(op="remove", section="operator", index=1),
        set_value("operator", 0, gravity="0 0 0"),
        dict(op="add", section="renderer", name="sprite"),
    ]
    if mode != "definition":
        steps.append(set_value("instance", controlpoint1="-96 42 0"))
    limits = {"lifetimerandom": .55, "sizerandom": 22, "velocityrandom": "120 0 0" if mode == "motion" else "0 0 0",
              "colorrandom": "255 0 0"}
    require({v["name"] for v in data["initializer"]} == set(limits), "unexpected initializers")
    for i, item in enumerate(data["initializer"]):
        value = limits[item["name"]]
        steps.append(set_value("initializer", i, min=value, max=value))
    draft = api("particle_get", **q, steps=steps)
    result = api("particle_edit", **q, expected=initial["signature"], steps=steps)
    require(result["addedFiles"] == 1 and result["changed"], "particle system not stored independently")
    api("scene_undo")
    require(api("particle_get", **q) == initial, "undo of particle creation")
    api("scene_redo")
    edited = api("particle_get", **q)
    spec = edited["nodes"][0]["definition"]
    require(draft["nodes"][0]["definition"] == spec and edited["particleCheck"]["ready"], "edited particle definition")
    require(spec["renderer"][0]["name"] == "sprite" and spec["controlpoint"][1]["offset"] == "96 42 0",
            "wrong control point or renderer")
    api("project_export", output=mode, preview=False)
    file = api.root/mode/"scene.pkg"
    project = json.loads((file.parent/"project.json").read_bytes())
    require(isinstance(project.get("general", {}).get("properties"), dict), "missing properties object")
    scene = read_scene(file)[0]
    obj, = scene["objects"]
    require(obj["particle"] == result["file"], "incorrect layer reference")
    raw = definitions(file)
    require(raw[initial["file"]] == (assets/initial["file"]).read_bytes(), "base particle overwritten")
    graph(edited, raw, obj["particle"], {"": spec})
    api("scene_open", input=mode+"/project.json", discard=True)
    require(api("particle_get", **q) == edited, "saved particle readback")
    proof = api("asset_check", root=root)
    require(proof["particleCheck"] == dict(ready=True, instances=1, systems=1, materials=1, textures=1) and
            not proof["counts"]["missing"] and not proof["counts"]["blocked"], "unresolved particle dependencies")
    return sha256(file.read_bytes()).hexdigest()


def red_box(frame):
    r, g, b = frame.convert("RGB").split()
    mask = ImageChops.subtract(r, ImageChops.lighter(g, b))
    return mask.point(lambda v: 255 if v >= 34 else 0).getbbox()


def play(api, mode):
    require(api("scene_status")["dirty"] is False, "play only a reopened project")
    samples = []
    try:
        api("native_start", width=640, height=360)
        start = time.monotonic()
        while time.monotonic()-start < (4.5 if mode == "motion" else 3):
            box = red_box(capture(api))
            samples.append(box)
            if mode != "motion" and len(samples) > 16 and all(samples[-12:]):
                break
    finally:
        api("native_stop")
    visible = [b for b in samples if b]
    require(len(visible) >= 10, "insufficient red frames")
    center_y = [(t+b)/2 for _, t, _, b in visible]
    dy = max(abs(y-138) for y in center_y)
    require(dy <= 1, "control point Y mismatch")
    if mode == "motion":
        # At 120 px/s, a .55 s lifetime should span about 66 px excluding the halo.
        tips = [r-224 for l, _, r, _ in visible if l < 232]
        peak = max(tips, default=0)
        require(55 <= peak <= 83 and sum(55 <= x <= 83 for x in tips) >= 6, f"particle reach {tips}")
        require(all(b is None for b in samples[-6:]), "bounded emitter failed to clear")
        return dict(frames=len(samples), visible=len(visible), maximumYError=dy, reach=peak,
                    emptyTail=next(i for i, b in enumerate(reversed(samples)) if b))
    center_x = [(l+r)/2 for l, _, r, _ in visible]
    anchor = 416 if mode == "definition" else 224
    dx = max(abs(x-anchor) for x in center_x)
    require(dx <= 1 and all(samples[-6:]), "control point X mismatch")
    return dict(frames=len(samples), visible=len(visible), maximumXError=dx, maximumYError=dy,
                x=median(center_x), y=median(center_y))


def scenarios(args):
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    report, hashes = {}, {}
    for mcp in (False, True):
        with ExitStack() as stack:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory()))/"particle"
            api = Session(stack, args.exe, args.player, args.assets, root, mcp)
            results = {}
            for mode in ("definition", "instance", "motion"):
                digest = write_scene(api, args.assets, mode)
                if mcp:
                    require(hashes[mode] == digest, "CLI/MCP package changed")
                hashes[mode] = digest
                results[mode] = play(api, mode) if args.player else dict(verified=True)
                print("MCP" if mcp else "CLI", mode, results[mode], flush=True)
            report["mcp" if mcp else "cli"] = results
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "assets", "report", "source", "player"):
        parser.add_argument("--"+key, type=Path, required=key not in ("source", "player"))
    parser.add_argument("--preflight", action="store_true", help="Build and verify the three native scenes offline")
    args = parser.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe = args.exe.resolve(strict=True)
    args.assets = args.assets.resolve(strict=True)
    if args.source:
        args.source = args.source.resolve(strict=True)
    report = args.report.resolve()
    require(sum(bool(v) for v in (args.player, args.source, args.preflight)) == 1,
            "select exactly one of --player, --source or --preflight")
    require(report.suffix == ".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.assets.parent) and
            (not args.source or not report.is_relative_to(args.source.resolve())), "choose a separate report")
    result = offline(args) if args.source else scenarios(args)
    report.write_text(json.dumps(result, indent=2)+"\n", encoding="utf8")
    print(result)
