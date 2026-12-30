"""Offline watch-point coverage or serial, opt-in native checks on trusted, isolated scenes."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import hashlib
import json
import os
import shutil
import time
from probe_structure import index, take
from pathlib import Path
import tempfile
from verify_live import Session, require, digest
from verify_canvas import Pair
from verify_scripts import fields, read_scene


def offline(args):
    paths = sorted(args.source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 scenes")
    total = Counter()
    seen = {}
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api = Pair(stack, args.exe, tmp, args.source, args.assets.parent)
        for package in paths:
            original = package.stat()
            for _, field in fields(read_scene(package)[0]):
                source = field["script"]
                key = hashlib.sha256(source.encode()).hexdigest()
                if key not in seen:
                    check = api("script_check", source=source)
                    if not check["ok"]:
                        seen[key] = None
                    else:
                        info = api("script_watchpoints", source=source)
                        require(info["sha256"] == key, "watch source changed")
                        for event in info["events"]:
                            require(event["name"] in check["events"], "unexpected export")
                            require(1 <= event["line"] <= event["endLine"] <= check["lines"], "function bounds")
                            require(all(event["line"] <= i <= event["endLine"] for i in
                                        event["returns"] + event["lines"]), "callback range")
                        seen[key] = info["events"]
                events = seen[key]
                total["attached"] += 1
                if events is None:
                    total["syntaxIssues"] += 1
                else:
                    total["withPoints"] += bool(events)
                    total["noCallback"] += not events
                    total["updates"] += any(e["name"] == "update" for e in events)
                    total["events"] += len(events)
                    total["statements"] += sum(len(e["lines"]) for e in events)
            total["scenes"] += 1
            after = package.stat()
            require((original.st_size, original.st_mtime_ns) == (after.st_size, after.st_mtime_ns), "source changed")
    total["unique"] = len(seen)
    require(total["attached"] == 1205 and len(seen) == 156 and total["syntaxIssues"] == 1, "wrong source corpus")
    return dict(total)


MOVEMENT = """'use strict';
let n=0;
export function update(v) {
    const amount=3.25;
    ++n;
    const label='试验 🌟';
    const yes=true;
    if(n%2===0) return new Vec3(240+amount, v.y, 0);
    return new Vec3(240, 310, 0);
}
"""

BAD = """export function update(value) {
    const offset = 5;
    throw new Error('probe');
}
"""

UNREACHED = """export function update(value) {
    if (value.x<0) {
        const point=1;
    }
    return value;
}
"""


def values(sample):
    return {v["name"]: v.get("value") for v in sample["values"]}


def checked(api, **kw):
    before = api("scene_status")
    info = api("script_get", id=kw["id"], path=kw["path"])
    result = api("script_watch", trusted=True, expectedHash=info["sha256"], **kw)
    require(result["source"] == "Wallpaper Engine" and result["instrumentedCopy"], "unexpected source")
    require(result["sha256"] == info["sha256"] and result["stored"] == info["fallback"], "wrong script")
    require(api("scene_status") == before and api("script_get", id=kw["id"], path=kw["path"]) == info,
            "script observation modified document")
    require(not api("native_status")["active"] and not list(api.root.glob("wpe-native-*")), "session not closed")
    samples = result["samples"]
    require(all(b["sequence"] > a["sequence"] and b["seconds"] >= a["seconds"]
                for a, b in zip(samples, samples[1:])), "stale frames")
    if result["state"] == "observed":
        require(result["complete"] and len(samples) == kw["samples"], "incomplete collection")
    return result


def markers(args, mcp):
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory())) / "test"
        api = Session(stack, args.exe, args.player, args.assets, root, mcp)
        api("scene_new", title="Observation test", width=640, height=360, background="#000000")
        lid = api("solid_create", width=44, height=44, color="#ffa030")["id"]
        api("canvas_transform", id=lid, x=240, y=310)
        target = dict(id=lid, path="/origin")
        api("script_edit", **target, source=MOVEMENT)
        api("scene_save", output="original.pkg")
        stats = {}
        for mode, names in [("return", ["$return", "n", "amount", "missing"]),
                            ("entry", ["v.y", "engine.runtime", "engine.canvasSize"]),
                            ("before", ["label", "yes", "n", "amount"])]:
            result = checked(api, **target, mode=mode, expressions=names, samples=6, intervalMs=20,
                             **({"line": 8} if mode == "before" else {}))
            require(result["state"] == "observed", "no valid "+mode+" samples: "+result["state"])
            for sample in result["samples"]:
                data = values(sample)
                if mode == "return":
                    even = data["n"] % 2 == 0
                    require(sample["line"] == (8 if even else 9), "branch mismatch")
                    require(data["$return"] == [243.25 if even else 240, 310, 0], "wrong observed vector")
                    missing = sample["values"][-1]
                    require(missing["type"] == "unavailable" and missing["reason"] == "ReferenceError",
                            "unreadable member did not report its own error")
                if mode == "entry":
                    require(sample["line"] == 3 and data["v.y"] == 310 and data["engine.canvasSize"] == [640, 360],
                            "wrong entry arguments")
                    require(sample["seconds"] == data["engine.runtime"], "wrong runtime")
                if mode == "before":
                    require(sample["line"] == 8 and data["label"] == "试验 🌟" and data["yes"] is True, "lost text or type")
                if mode != "entry":
                    require(data["n"] == sample["sequence"] and data["amount"] == 3.25, "wrong local values")
            stats[mode] = len(result["samples"])
            print("mcp" if mcp else "cli", mode, stats[mode], flush=True)
        api("script_edit", **target, source=BAD)
        fault = checked(api, **target, expressions=["value", "offset"], samples=1)
        require(fault["state"] == "exception" and not fault["complete"], "missing native exception")
        e = fault["samples"][0]
        require(e["line"] == 3 and "probe" in e["message"], "fault message or location")
        stats["faultLine"] = e["line"]
        api("script_edit", **target, source=UNREACHED)
        absent = checked(api, **target, mode="before", line=3, expressions=["value"], samples=1)
        require(absent["state"] == "not-reached" and not absent["samples"] and absent["waitingFrames"],
                "unreached statement reported data")
        stats["notReached"] = True
        api("scene_undo")
        require(api("script_get", **target)["script"] == BAD, "undo after watch")
        api("scene_redo")
        require(api("script_get", **target)["script"] == UNREACHED, "redo after watch")
        api("scene_undo")
        api("scene_undo")
        api("scene_save", output="after.pkg")
        require((root/"original.pkg").read_bytes() == (root/"after.pkg").read_bytes(), "observation leaked to export")
        return stats



# Only reviewed declarations from these two local samples may run. All
# identifiers below are anonymous content checks. No artwork goes into git.
def selected(args, mcp):
    paths = sorted(args.source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 scenes")
    targets = {(4995, "origin"): "6324be83b0f271b614cfa7eb8bd3ca0dfc3f2d4f6d237e3a28b18152e0701665",
               (1293, "text"): "d0a2047309d9f39537928bcde330e48b899d3d2533866509b57d6fac661cd027",
               (267, "text"): "e2f4c170b23c53f4c67b312f4fa832d103a3c95c933cc26db9f6ef11732a5887"}
    s24 = {o["id"]: o for o in read_scene(paths[23])[0]["objects"]}
    for (lid, field), sha in targets.items():
        data = json.dumps(s24[lid][field], sort_keys=True).encode()
        require(hashlib.sha256(data).hexdigest() == sha, "S24 script or input changed")
    project = json.loads((paths[23].parent / "project.json").read_text(encoding="utf-8-sig"))
    defaults = {"x8": .92400002, "y6": .193, "_24": True, "newproperty8": False}
    for key, value in defaults.items():
        require(project["general"]["properties"][key]["value"] == value, "S24 default changed")

    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        root = tmp / "test"
        copy = tmp / "s05.pkg"
        shutil.copyfile(paths[4], copy)
        require(digest(copy).hex() == "9077b8d3f6a9c5532e12bf8db38b658f52e606fb2e45b97d0b31e93b4b8b9f2a",
                "S05 assets changed")
        api = Session(stack, args.exe, args.player, args.assets, root, mcp)
        stats = {}

        def blank(name):
            api("scene_new", title="Observed properties", width=3840, height=2160, background="#000000", discard=True)
            api("project_export", output=name, format="loose", preview=False)
            return root / name

        def store(path, data):
            path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")

        def opened(path):
            return json.loads(path.read_text(encoding="utf-8-sig"))

        # Preserve the original four video textures, model, material and
        # package-specific blend program. Omit every unrelated layer and shader.
        folder = blank("weights")
        scene = opened(folder / "scene.json")
        scene["objects"] = [next(o for o in read_scene(copy)[0]["objects"] if o["id"] == 13)]
        store(folder / "scene.json", scene)
        manifest = opened(folder / "wpe-package.json")
        with copy.open("rb") as f:
            _, base, entries = index(f, copy.stat().st_size)
            for name, (offset, size) in entries.items():
                if name == "scene.json" or "/workshop/" in name:
                    continue
                target = (folder / name).resolve()
                require(target.is_relative_to(folder) and not target.exists(), "invalid dependency")
                target.parent.mkdir(exist_ok=True, parents=True)
                f.seek(base + offset)
                target.write_bytes(take(f, size))
                manifest["entries"].append(name)
        require(len(manifest["entries"]) == 11, "wrong blend dependency set")
        store(folder / "wpe-package.json", manifest)
        api("scene_open", input="weights", discard=True)
        weight_path = "/effects/0/passes/0/constantshadervalues/multiply"
        stats["S05"] = []

        def smooth(a, b, t):
            f = max(0, min(1, (t-a)/(b-a)))
            return f*f*(3-2*f)

        for suffix, start, end in [("", 4, 10), ("2", 10, 17), ("3", 17, 20)]:
            response = checked(api, id=13, path=weight_path+suffix, samples=3, intervalMs=30,
                               expressions=["$return", "engine.timeOfDay", "START_HOUR", "END_HOUR"])
            require(response["state"] == "observed", "S05 weight unavailable: "+response["state"])
            for row in response["samples"]:
                v = values(row)
                t = v["engine.timeOfDay"]*24
                require(v["START_HOUR"] == start and v["END_HOUR"] == end, "S05 wrong time range")
                expected = smooth(start-.04, start, t) * smooth(end, end-.04, t)
                require(abs(v["$return"] - expected) < .002, "S05 observed weight disagrees")
            stats["S05"].append(len(response["samples"]))
            print("S05 weight", start, end, stats["S05"][-1], flush=True)

        # Reuse the reviewed origin, clock and FPS bindings verbatim. Keep the
        # group, isolate from media callbacks and use generic text for output.
        folder = blank("clock")
        scene = opened(folder / "scene.json")
        scene["objects"] = [{"id": 4995, "name": "Components", "origin": s24[4995]["origin"],
                             "visible": True, "scale": "1 1 1", "solid": False}]
        for i, lid in enumerate((267, 1293)):
            scene["objects"].append({"id": lid, "name": "Label", "parent": 4995, "text": s24[lid]["text"],
                                     "origin": f"0 {i*100} 0", "pointsize": 28, "font": "systemfont_arial",
                                     "color": "1 1 1", "visible": True})
        store(folder / "scene.json", scene)
        meta = opened(folder / "project.json")
        for key, value in defaults.items():
            spec = dict(text=key, value=value, type="bool" if isinstance(value, bool) else "slider")
            if spec["type"] == "slider":
                spec.update(min=0, max=1, precision=4)
            meta["general"]["properties"][key] = spec
        store(folder / "project.json", meta)
        api("scene_open", input="clock", discard=True)
        group = checked(api, id=4995, path="/origin", samples=4, expressions=[
                        "$return", "scriptProperties.x", "scriptProperties.y", "engine.canvasSize"])
        require(group["state"] == "observed", "S24 group unavailable: "+group["state"])
        for axis, key in [("x", "x8"), ("y", "y6")]:
            baseline = group["baselines"]["scriptProperties."+axis]
            require(baseline == {"stored": .5, "user": key, "projectDefault": defaults[key]}, "wrong input baseline")
        for row in group["samples"]:
            v = values(row)
            require(v["engine.canvasSize"] == [3840, 2160], "observation changed canvas size")
            for k, axis, length, col in [("x8", "x", 3840, 0), ("y6", "y", 2160, 1)]:
                require(abs(v["scriptProperties."+axis] - defaults[k]) < .00001 and
                        abs(v["$return"][col]-defaults[k]*length) < .01, "S24 position or binding mismatch")
        stats["S24Group"] = len(group["samples"])
        stats["S24Position"] = [round(x, 4) for x in v["$return"]]
        started = time.time()
        clock = checked(api, id=267, path="/text", samples=4, expressions=[
                        "$return", "hours", "minutes", "scriptProperties.use24hFormat"])
        require(clock["state"] == "observed", "clock not observed")
        allowed = {time.strftime("%H:%M", time.localtime(t)) for t in range(int(started)-1, int(time.time())+2)}
        for row in clock["samples"]:
            v = values(row)
            require(v["$return"] in allowed and v["hours"]+":"+v["minutes"] == v["$return"]
                    and v["scriptProperties.use24hFormat"], "S24 clock mismatch")
        stats["S24Clock"] = len(clock["samples"])
        fps = checked(api, id=1293, path="/text", samples=10, intervalMs=100,
                      expressions=["$return", "n", "fps", "scriptProperties.active"])
        require(fps["state"] == "observed", "FPS not observed")
        readings = [values(row) for row in fps["samples"]]
        require(any(s["$return"].startswith("fps: ") and s["$return"][5:].isdigit() and s["fps"] > 0
                    and s["scriptProperties.active"] for s in readings), "S24 counter did not refresh")
        stats["S24FPS"] = len(readings)
        return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "assets", "report", "source", "player"):
        parser.add_argument("--"+key, type=Path, required=key not in ("source", "player"))
    args = parser.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe = args.exe.resolve(strict=True)
    args.assets = args.assets.resolve(strict=True)
    report = args.report.resolve()
    require(args.player or args.source, "provide local samples or an authorized player")
    require(report.suffix == ".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.assets.parent) and
            (not args.source or not report.is_relative_to(args.source.resolve())), "choose a separate report")
    if args.player:
        os.environ["WPE_TEST_UNATTENDED"] = "1"
        result = {"cli": markers(args, False), "mcp": markers(args, True)}
        if args.source:
            result["cli"]["selected"] = selected(args, False)
            result["mcp"]["selected"] = selected(args, True)
        require(result["cli"] == result["mcp"], "CLI/MCP observations differ")
    else:
        result = offline(args)
    report.write_text(json.dumps(result, indent=2)+"\n", encoding="utf8")
    print(result)


if __name__ == "__main__":
    main()
