"""Read-only comparison of scene property tracks and independent native marker tests."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import tempfile
import time

from probe_structure import SCENE, index, member_span, require, same_bytes, take
from verify_canvas import Pair, read_scene, identical
from verify_component_pixels import capture
from verify_live import Session, verify_png
from verify_scripts import pointer


def fields(data, path=()):
    if isinstance(data, list):
        for i, child in enumerate(data):
            yield from fields(child, (*path, i))
    if isinstance(data, dict):
        if isinstance(data.get("animation"), dict):
            yield path, data
        for key, child in data.items():
            yield from fields(child, (*path, key))


def outside(data, paths):
    text = data.decode()
    start = len(text) - len(text.lstrip("\ufeff \t\n\r"))
    spans = []
    for path in paths:
        a = start
        for key in path:
            a, b = member_span(text, a, key)
        spans.append((a, b))
    cursor, parts = 0, []
    for a, b in sorted(spans):
        require(a >= cursor, "overlapping edit ranges")
        parts.append(text[cursor:a])
        cursor = b
    return parts + [text[cursor:]]


def archive(source, saved, expected, masks):
    with source.open("rb") as a, saved.open("rb") as b:
        va, ba, ea = index(a, source.stat().st_size)
        vb, bb, eb = index(b, saved.stat().st_size)
        require((va, ba, list(ea)) == (vb, bb, list(eb)), "package order")
        for key, (pa, na) in ea.items():
            pb, nb = eb[key]
            a.seek(ba + pa)
            b.seek(bb + pb)
            if key == SCENE:
                original, edited = take(a, na), take(b, nb)
                require(json.loads(edited) == expected, "changed unrelated field or incorrect animation")
                require(outside(original, masks) == outside(edited, masks), "modified unrelated scene bytes")
            else:
                require(na == nb, "asset length")
                same_bytes(a, b, na)
    return len(ea)-1


def offline(args):
    paths = sorted(args.source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 scene packages")
    totals = Counter()
    with ExitStack() as stack:
        work = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api = Pair(stack, args.exe, work, args.source, args.assets.parent)
        for n, file in enumerate(paths, 1):
            before = file.stat()
            scene = read_scene(file)[0]
            api("scene_open", input=str(file), discard=True)
            catalog = api("timeline_list")
            existing = list(fields(scene))
            actual = {(r["id"], r["path"]): r for r in catalog["tracks"]}
            require(len(existing) == catalog["count"] == len(actual), "track discovery")
            totals["trackedScenes"] += bool(existing)
            totals["tracks"] += len(existing)
            totals["channels"] += catalog["channels"]
            totals["keys"] += catalog["keys"]
            steps, masks, changes = [], [], []
            relock = None
            for path, field in existing:
                layer = scene["objects"][path[1]]
                params = dict(id=layer["id"], path=pointer(path[2:]))
                meta = actual[(layer["id"], params["path"])]
                desc = api("timeline_get", **params)
                anim = field["animation"]
                require(desc["editable"] and not desc["locked"] and desc["animation"] == anim, "lossy track read")
                require(meta["script"] == ("script" in field) and meta["bound"] == ("user" in field), "track metadata")
                totals["scripted"] += int(meta["script"])
                for c in range(meta["channels"]):
                    for k in anim[f"c{c}"]:
                        observed = api("timeline_sample", frame=k["frame"], **params)
                        require(observed["channels"][c] == k["value"], "key position drift")
                        expected = k["value"] + (desc["base"][c] if anim.get("relative") else 0)
                        require(abs(observed["values"][c]-expected) < 1e-7, "relative key")
                key = anim["c0"][0]
                value = .3125 if key["value"] != .3125 else .9375
                steps.append(dict(op="key", channel=0, frame=key["frame"], value=value, **params))
                masks.append((*path, "animation"))
                key["value"] = value
                changes.append((params, anim))
            if not existing:
                if len(scene["objects"]) == 1 and scene["objects"][0].get("locktransforms") is True:
                    relock = scene["objects"][0]["id"]
                    api("timeline_edit", steps=[dict(op="create", id=relock, path="/origin")], fail=True)
                    api("layer_lock", id=relock, locked=False)
                    totals["relocked"] += 1
                for i, layer in enumerate(scene["objects"]):
                    available = api("timeline_targets", id=layer["id"])
                    targets = [t for t in available["targets"] if not t["implicit"] and t["path"].count("/") == 1]
                    if available["locked"] or not targets:
                        continue
                    key = targets[0]["path"][1:]
                    params = dict(id=layer["id"], path="/"+key)
                    steps = [dict(op="create", name="Test", mode="mirror", length=48, fps=24, **params),
                             dict(op="key", frame=36, channel=0, value=.25, interpolation="smooth", **params)]
                    trial = api("timeline_get", steps=steps, **params)
                    anim = trial["animation"]
                    require(anim["options"]["length"] == 48 and anim["options"]["fps"] == 24 and
                            anim["c0"][-1]["frame"] == 36 and anim["c0"][-1]["value"] == .25 and
                            anim["c0"][-1]["front"]["magic"], "invalid draft")
                    frozen = anim["c0"][-1]
                    edit = steps+[
                        dict(op="move", keys=[dict(channel=0, frame=36)], offset=-5, **params),
                        dict(op="paste", keys=[dict(channel=0, frame=33, snapshot=frozen)], **params)]
                    trial = api("timeline_get", steps=edit, **params)["animation"]["c0"]
                    require(trial[1:] == [dict(frozen, frame=31), dict(frozen, frame=33)], "move left, paste")
                    api("timeline_get", steps=edit+[edit[-1]], fail=True, **params)
                    if not isinstance(layer[key], dict):
                        layer[key] = {"value": layer[key]}
                    layer[key]["animation"] = anim
                    masks = [("objects", i, key)]
                    changes.append((params, anim))
                    totals["added"] += 1
                    break
                else:
                    raise RuntimeError("no editable numeric target")
            old_status = api("scene_status")
            require(old_status["dirty"] == (relock is not None), "read or draft changed the document")
            api("timeline_edit", steps=steps+[dict(op="key", channel=6, frame=0, value=1, **params)], fail=True)
            require(api("scene_status") == old_status, "failed edit changed history")
            result = api("timeline_edit", steps=steps)
            require(result["changed"] and result["undoCount"] == old_status["undoCount"]+1, "non-atomic animation edit")
            api("scene_undo")
            require(api("timeline_list") == catalog, "undo")
            api("scene_redo")
            for params, anim in changes:
                require(api("timeline_get", **params)["animation"] == anim, "redo")
            if relock is not None:
                api("layer_lock", id=relock, locked=True)
            api("scene_save", output="edited.pkg")
            cli, mcp = (folder/"edited.pkg" for folder in (api.cli_root, api.mcp_root))
            identical(cli, mcp)
            totals["preservedAssets"] += archive(file, cli, scene, masks)
            api("scene_open", input="edited.pkg")
            for params, anim in changes:
                require(api("timeline_get", **params)["animation"] == anim, "reopen")
            api("scene_close")
            cli.unlink()
            mcp.unlink()
            require(before.st_mtime_ns == file.stat().st_mtime_ns and before.st_size == file.stat().st_size, "source changed")
            totals["scenes"] += 1
            print(f"S{n:02d}: {len(existing)} tracks, {len(changes)} checked", flush=True)
    require((totals["tracks"], totals["channels"], totals["keys"], totals["scripted"]) == (81, 123, 582, 32),
            "unexpected sample set")
    return dict(totals)


def author(api, mode, name="", preroll=0):
    api("scene_new", title="WPE native timeline", width=640, height=360, background="#000000", discard=True)
    marker = api("solid_create", width=24, height=24, color="#ff0000")["id"]
    api("canvas_transform", id=marker, x=80, y=180)
    ref = dict(id=marker, path="/origin")
    steps = [dict(**ref, op="create", name=name, mode=mode, length=60+preroll, fps=40)]
    if preroll:
        steps.append(dict(**ref, op="key", channel=0, frame=preroll, value=80))
    steps.append(dict(**ref, op="key", channel=0, frame=60+preroll, value=560))
    api("timeline_edit", steps=steps)
    return ref


def red_marker(im, width=24):
    r, g, b = im.split()
    box = r.point(lambda value: 255 if value > 127 else 0).getbbox()
    if box is None:
        return None
    # Some Windows builds composite the two rounded client corners in grey.
    # No other pixel may contain blue or green, including the receipt area.
    from PIL import ImageChops
    if max(g.getextrema()[1], b.getextrema()[1]) > 2:
        diff = ImageChops.lighter(g, b)
        w, h = im.size
        require(not diff.crop((12, 0, w-12, h)).getbbox() and not diff.crop((0, 0, w, h-12)).getbbox(),
                "unexpected marker pixels")
        for x in (*range(12), *range(w-12,w)):
            for y in range(h-12,h):
                rgb = im.getpixel((x,y))
                require(rgb[0] == rgb[1] == rgb[2] <= 64, "unexpected color in client corner")
    x1, y1, x2, y2 = box
    require(abs((y1+y2)*180/im.height-180) < 1 and abs((x2-x1)*640/im.width-width) < 2,
            f"wrong native marker geometry, width {(x2-x1)*640/im.width} expected {width}")
    return (x1+x2)*320/im.width


def seek_frames(api):
    from PIL import Image
    ref = author(api, "single")
    api("scene_save", output="before.pkg")
    before = api("scene_status")
    stats = []
    child = dict(id=ref["id"], path="/scale")
    cases = [
        ([], [0, 15.5, 30, 35.75, 60, 10]),
        ([dict(**ref, op="key", channel=0, frame=0, interpolation="smooth"),
          dict(**ref, op="key", channel=0, frame=60, interpolation="smooth")], [15, 52.5]),
        ([dict(**ref, op="key", channel=0, frame=60, interpolation="step")], [59, 59.5, 60]),
        ([dict(**ref, op="options", relative=True, name='Track "ユ"'),
          dict(**ref, op="key", channel=0, frame=0, front=dict(x=.5, y=40)),
          dict(**ref, op="key", channel=0, frame=60, back=dict(x=-.5, y=-40))], [15, 45]),
        ([dict(**child, op="create", mode="single", length=60, fps=40),
          dict(**child, op="key", channel=0, frame=60, value=3),
          dict(**child, op="link", parent=ref["path"])], [45, 15, 30, 0])
    ]
    try:
        previous = ""
        for kind, (steps, positions) in enumerate(cases):
            options = dict(steps=steps) if steps else {}
            window = None
            for i, f in enumerate(positions):
                linked = kind == 4
                requested = dict(**(child if linked else ref), **options, frame=f)
                expected = api("timeline_sample", **ref, **options, frame=f)["values"][0]
                width = 24*api("timeline_sample", **requested)["values"][0] if linked else 24
                print("seek", kind, f, flush=True)
                result = api("timeline_seek", **requested, stabilize=True, keepOpen=True, trusted=True, output="shot.png")
                clock = result["timeline"]
                require(clock["path"] == requested["path"] and clock["rootPath"] == ref["path"], "wrong group")
                sent = f+.0001 if 0 < f < 60 and f == int(f) else f
                require(clock["commandFrame"] == sent and clock["requestedFrame"] == f, "wrong seek adjustment")
                require(result["sourceMatch"] and clock["frameConfirmed"] and clock["receipt"] == i+1 and
                        result["reusedWindow"] == (i != 0) and clock["draft"] == bool(steps), "frame acknowledgement")
                if i == 0:
                    window = result["windowName"]
                    require(window != previous, "changed draft requires a fresh player snapshot")
                require(window == result["windowName"], "lost preview while seeking")
                path = api.root/"shot.png"
                verify_png(path, result)
                with Image.open(path) as image:
                    actual = red_marker(image.convert("RGB"), width)
                path.unlink()
                require(actual is not None and abs(actual-expected) <= 1, f"marker mismatch at {f}: {actual} vs {expected}")
                stats.append(dict(case=kind, frame=f, actual=round(actual, 4), expected=round(expected, 4),
                                  width=round(width, 4), reused=bool(i), ms=result["elapsedMs"]))
                previous = window
    finally:
        api("native_stop")
    require(api("scene_status") == before, "seek changed undo state")
    api("scene_save", output="after.pkg")
    identical(api.root/"before.pkg", api.root/"after.pkg")
    return stats


def play_export(api, mode):
    # The native animation starts before WGC has delivered a frame. A one-shot
    # clip cannot wrap back to the missed start. Hold the origin for one second
    # without changing the 60-frame motion, the actual seek cases or thresholds.
    author(api, mode, "Travel", preroll=40 if mode == "single" else 0)
    api("project_export", output=mode, preview=False)
    api("scene_open", input=mode+"/project.json", discard=True)
    track = api("timeline_list")["tracks"]
    require(len(track) == 1 and track[0]["options"]["mode"] == mode, "export track options")
    require(not api("scene_controls")["controls"], "temporary controls leaked to export")
    series = []
    try:
        api("native_start", width=640, height=360)
        start = time.monotonic()
        while time.monotonic()-start < 8:
            x = red_marker(capture(api))
            if x is None:
                continue
            require(79 <= x <= 561, "native position outside animation")
            series.append(x)
            delta = [b-a for a, b in zip(series, series[1:])]
            if mode == "single" and len(series) > 10 and all(t >= 559 for t in series[-6:]):
                break
            if mode == "loop" and sum(d < -240 for d in delta) >= 2:
                break
            if mode == "mirror" and max(series) > 538 and min(series[series.index(max(series)):]) < 102 and x > 190:
                break
    finally:
        api("native_stop")
    require(len(series) > 10 and max(series)-min(series) > 340, "insufficient motion: "+str(series[:12]))
    changes = [b-a for a,b in zip(series,series[1:])]
    pos = sum(2 < d < 160 for d in changes)
    neg = sum(-160 < d < -2 for d in changes)
    wraps = sum(d < -240 for d in changes)
    require(pos >= 3, "missing forward motion")
    if mode == "single":
        require(neg == 0 and wraps == 0 and min(series[-6:]) >= 559, "single did not stop at end")
    if mode == "mirror":
        require(neg >= 4 and wraps == 0 and max(series) > 538 and
                min(series[series.index(max(series)):]) < 102 and series[-1] > 190, "mirror reversal")
    if mode == "loop":
        require(wraps >= 2 and neg == 0, "loop did not restart")
    return dict(frames=len(series), forward=pos, reverse=neg, wraps=wraps, minimum=min(series), maximum=max(series))


def live(args):
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    report = {}
    for mcp in (False, True):
        with ExitStack() as stack:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory()))/"timeline"
            api = Session(stack, args.exe, args.player, args.assets, root, mcp)
            stats = dict(seek=seek_frames(api))
            for mode in ("single", "loop", "mirror"):
                stats[mode] = play_export(api, mode)
                print("MCP" if mcp else "CLI", mode, stats[mode], flush=True)
            report["mcp" if mcp else "cli"] = stats
    return report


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
