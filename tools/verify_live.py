"""Opt-in Windows verification of live Wallpaper Engine frames via CLI and MCP."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import copy
import ctypes as ct
from ctypes import wintypes as wt
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import tempfile
import time

from PIL import Image, ImageStat

from probe_structure import require
from verify_canvas import (ROOT, Pair, TOLERANCE, check_state, close, expect_vector, identical,
                           read_scene, validate_output, vector)

WIDTH, HEIGHT = 640, 360
FRAMES = 4
TIMEOUT_MS = 20_000
TOOLS = {"native_start", "native_frame", "native_status", "native_stop"}
# Keep only anonymous sample labels and numeric measurements in the report.
HEADER = dict(schema=1, requestedWidth=WIDTH, requestedHeight=HEIGHT, requiredFrames=FRAMES)


class Session:
    """One persistent process per interface, with no simultaneous live previews."""
    send = staticmethod(Pair.send)
    rpc = Pair.rpc

    def __init__(self, stack, exe, player, samples, root, mcp, assets=None):
        self.i = 0
        self.root, self.mcp = root, None
        self.player = player
        root.mkdir()
        args = ["mcp", "--root", root, "--read-root", samples] if mcp else ["session"]
        if mcp and player:
            args.extend(["--player", player])
        if mcp and assets:
            args.extend(["--read-root",assets])
        env = os.environ.copy()
        system = os.environ["SystemRoot"]
        env["PATH"] = os.pathsep.join([system, system + r"\System32"])
        for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"):
            env.pop(key, None)
        self.process = stack.enter_context(subprocess.Popen(
            [exe, *args], cwd=root, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            creationflags=subprocess.CREATE_NO_WINDOW))
        stack.callback(self.process.stdin.close)
        if mcp:
            self.mcp = self.process  # Pair.rpc uses this stream.
            self.rpc("initialize", protocolVersion="2025-11-25", capabilities={},
                     clientInfo=dict(name="live-check", version="1"))
            self.send(self.process, dict(jsonrpc="2.0", method="notifications/initialized"))
            require(TOOLS <= {t["name"] for t in self.rpc("tools/list")["tools"]},
                    "missing native MCP tools")

    def __call__(self, name, /, **args):
        if name in ("native_start", "script_watch", "timeline_seek", "native_spectrum", "wallpaper_play"):
            require(self.player is not None, "Do not launch a native window during offline checks")
            if not self.mcp:
                args["player"] = str(self.player)
        request = dict(name=name, arguments=args)
        if self.mcp:
            result = self.rpc("tools/call", **request)
            text = result["content"][0]["text"]
            require(not result["isError"], f"MCP {name} failed: {text[:160]}")
            data = result["structuredContent"]
            require(data == json.loads(text), "inconsistent MCP result")
            return data
        self.send(self.process, request)
        reply = json.loads(self.process.stdout.readline())
        require("result" in reply, f"CLI {name} failed: {reply.get('error', '')[:160]}")
        return reply["result"]


def digest(path):
    h = sha256()
    with path.open("rb") as f:
        while data := f.read(1024 * 1024):
            h.update(data)
    return h.digest()


def verify_png(path, frame):
    with Image.open(path) as image:
        w, h = image.size
        require(image.format == "PNG" and (w, h) == (frame["width"], frame["height"]),
                "native frame dimensions differ from PNG")
        rgba = image.convert("RGBA")
    # The original capture is BGRA. Qt checks all four source bytes before
    # replacing the unused alpha byte. Independently check the output RGBA.
    require(sha256(rgba.tobytes()).hexdigest() == frame["rgbaSha256"], "native PNG differs from Qt")
    center = rgba.crop((w // 8, h // 8, w - w // 8, h - h // 8))
    return sum(ImageStat.Stat(center).stddev[:3]) / 3


def frames(api):
    # The first metadata-only call waits for asynchronous capture without a
    # fixed startup sleep. Ignore uniform loading frames, not identical stills.
    deadline = time.monotonic() + TIMEOUT_MS / 1000
    previous = None
    good = []
    received = 0
    while len(good) < FRAMES:
        require(time.monotonic() < deadline, "insufficient nonuniform native frames")
        options = dict(output="capture.png") if received else dict(metadataOnly=True)
        data = api("native_frame", timeoutMs=TIMEOUT_MS, **options)
        received += 1
        number, timestamp = data["frame"], data["timestamp100ns"]
        require(type(number) is int and type(timestamp) is int and data["width"] > 0 and data["height"] > 0,
                "invalid frame metadata")
        if previous:
            require(number > previous[0] and timestamp > previous[1], "frame or timestamp did not advance")
        previous = number, timestamp
        require(data["sourceMatch"] is True and re.fullmatch("[0-9a-f]{16}", data["sourceHash"]),
                "client BGRA did not match the Qt input")
        require(re.fullmatch("[0-9a-f]{64}", data["rgbaSha256"]), "missing Qt pixel digest")
        if received == 1:
            require("pngBase64" not in data, "unexpected image payload")
            continue
        require(data["output"] == options["output"], "wrong capture destination")
        path = api.root / options["output"]
        contrast = verify_png(path, data)
        path.unlink()
        if contrast <= 3:
            good.clear()
            time.sleep(.08)
            continue
        good.append((timestamp, contrast, data["rgbaSha256"], data["width"], data["height"]))
    require(len({pair[3:] for pair in good}) == 1, "client size changed while sampling")
    return dict(width=good[-1][3], height=good[-1][4], frames=len(good),
                sourceMatches=received, pngVerified=received - 1, warmupFrames=received - 1 - FRAMES,
                distinctFrames=len({item[2] for item in good}),
                spanMs=round((good[-1][0] - good[0][0]) / 10000, 3),
                minContrast=round(min(item[1] for item in good), 2))


def check_snapshot(root, controls, edited):
    # The MCP root was created by this process and is never shared with the
    # desktop player or another test. Never search the global temp directory.
    projects = list(root.glob("wpe-native-*/project"))
    require(len(projects) == 1, "expected exactly one live MCP project")
    project = projects[0]
    require(project.resolve().is_relative_to(root), "snapshot escaped the test workspace")
    metadata = json.loads((project / "project.json").read_bytes())
    require(metadata["general"]["properties"] == controls, "native control definitions changed")
    identical(edited, project / "scene.pkg")


def capture(api, window, original, moved, dirty, controls, edited, exercise_interaction):
    require(not api("native_status")["active"], "live session was already active")
    name = None
    started = time.monotonic()
    try:
        result = api("native_start", width=WIDTH, height=HEIGHT)
        name = result["windowName"]
        status = api("native_status")
        require(name and status["windowName"] == name and status["active"] and not status["stale"],
                "native project did not start cleanly")
        data = frames(api)
        require(window(None, name), "named player window missing")
        if exercise_interaction:
            focused = api("native_focus")
            require(focused["active"] and focused["windowName"] == name
                    and type(focused["foreground"]) is bool, "wrong focus target")
            data["focusRequested"] = 1
            data["foreground"] = int(focused["foreground"])
            before = api("native_frame", metadataOnly=True)["timestamp100ns"]
            time.sleep(3)
            after = api("native_frame", metadataOnly=True)["timestamp100ns"]
            data["idleAdvanceMs"] = round((after - before) / 10000, 2)
            require(data["idleAdvanceMs"] >= 2750, "returned a stale frame after idle")
        require(api("scene_status") == dirty and api("canvas_state") == moved,
                "preview changed the document or selection")
        if api.mcp:
            check_snapshot(api.root, controls, edited)
        undo = api("scene_undo")
        require(not undo["dirty"] and undo["undoCount"] == 0 and undo["redoCount"] == 1
                and api("canvas_state") == original, "undo failed while previewing")
        status = api("native_status")
        require(status["active"] and status["stale"] and status["windowName"] == name,
                "snapshot did not become stale after undo")
    finally:
        # Only this session owns this pop-out. Never send window messages or
        # global player controls, including on failure or interrupted runs.
        if name or api("native_status")["active"]:
            api("native_stop")
        require(not api("native_status")["active"], "native session still active")
        deadline = time.monotonic() + 8
        while name and window(None, name) and time.monotonic() < deadline:
            time.sleep(.05)
        require(not name or not window(None, name), "named window did not close")
        if api.mcp:
            require(not any(api.root.glob("wpe-native-*")), "MCP snapshot not cleaned up")
    require(api("scene_status") == undo and api("canvas_state") == original, "stop changed history")
    data.update(windowClosed=1, staleVerified=1, undoVerified=1, dirtyPreserved=1,
                durationMs=round((time.monotonic() - started) * 1000))
    return data



def verify_one(apis, window, package, baseline, ref):
    source = package.stat()
    require(source.st_size == baseline["bytes"] and ref["files"] == baseline["entries"],
            "baseline package mismatch")
    before = digest(package)
    desc = package.with_name("project.json")
    metadata = desc.read_bytes()
    controls = json.loads(metadata)["general"]["properties"]
    require(len(controls) == ref["controls"], "control count differs from phase 5")
    scene, _, _ = read_scene(package)
    height = scene["general"]["orthogonalprojection"]["height"]
    row = {key: ref[key] for key in ("sample", "editedLayer", "dx", "controls", "bindings", "unchangedAssets")}
    edited = apis["cli"].root / "edited.pkg"
    for interface, api in apis.items():
        initial = api("scene_open", input=str(package))
        require(initial["hasProject"] and not initial["dirty"] and initial["objects"] == baseline["objects"],
                "unexpected initial document")
        bindings = api("scene_bindings")["bindings"]
        require(len(bindings) == ref["bindings"] and api("scene_controls")["controls"] == controls,
                "bindings or controls differ from phase 5")
        expected = copy.deepcopy(scene)
        lookup = {o["id"]: o for o in expected["objects"]}
        obj = lookup[ref["editedLayer"]]
        original = api("canvas_select", id=obj["id"])
        check_state(original, obj, lookup, height)
        moved = api("canvas_drag", dx=ref["dx"], dy=0)
        close(moved["canvasX"], original["canvasX"] + ref["dx"], TOLERANCE)
        close(moved["canvasY"], original["canvasY"], TOLERANCE)
        expect_vector(api, obj, "origin", (moved["x"], moved["y"], vector(obj, "origin")[2]))
        check_state(moved, obj, lookup, height)
        dirty = api("scene_status")
        require(dirty["dirty"] and dirty["undoCount"] == 1, "missing pending edit")
        row[interface] = capture(api, window, original, moved, dirty, controls, edited,
                                 ref["sample"] == "S16")
        require(api("scene_bindings")["bindings"] == bindings and api("scene_controls")["controls"] == controls,
                "controls or bindings did not survive preview and undo")
        require(api("scene_redo") == dirty and api("canvas_state") == moved, "redo failed after stopping")
        require(not api("scene_save", output=edited.name)["dirty"], "standalone save failed")
        api("scene_close")
        if api.mcp:
            identical(edited, api.root / edited.name)
        else:
            require(validate_output(package, edited, expected) == ref["unchangedAssets"],
                    "edited resources differ from phase 5")
    require(package.stat().st_mtime_ns == source.st_mtime_ns and digest(package) == before
            and desc.read_bytes() == metadata, "source project changed")
    for api in apis.values():
        (api.root / edited.name).unlink()
    return row


def checkpoint(path, records):
    rows = [records[label] for label in sorted(records)]
    totals = Counter()
    for row in rows:
        totals.update(controls=row["controls"], bindings=row["bindings"],
                      unchangedAssets=row["unchangedAssets"], sourceUnchanged=1,
                      standaloneIdentical=1, mcpSnapshotIdentical=1)
        for interface in ("cli", "mcp"):
            capture = row[interface]
            totals.update({key: capture[key] for key in ("frames", "sourceMatches", "pngVerified",
                          "warmupFrames", "staleVerified", "undoVerified", "dirtyPreserved")})
            totals.update(windowsClosed=capture["windowClosed"],
                          windowsWithVariation=int(capture["distinctFrames"] > 1))
    report = dict(HEADER, samples=len(rows), totals=totals, packages=rows)
    # A partial write must never destroy the last complete checkpoint.
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        temporary = Path(f.name)
        f.write((json.dumps(report, indent=2) + "\n").encode())
    try:
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def resume(path, refs):
    if not path.exists():
        return {}
    report = json.loads(path.read_bytes())
    require(isinstance(report, dict) and all(report.get(k) == v for k, v in HEADER.items()),
            "choose a new report or a compatible live checkpoint")
    records = {}
    for row in report["packages"]:
        label = row["sample"]
        require(label in refs and label not in records, "unexpected checkpoint sample")
        for key in ("editedLayer", "dx", "controls", "bindings", "unchangedAssets"):
            require(row[key] == refs[label][key], "checkpoint differs from phase 5")
        for interface in ("cli", "mcp"):
            stats = row[interface]
            require(stats["frames"] >= FRAMES and stats["windowClosed"] == 1 and
                    all(type(n) in (int, float) for n in stats.values()), "invalid checkpoint measurements")
        records[label] = row
    require(len(records) == report["samples"], "incomplete checkpoint")
    return records


def main():
    refs = {r["sample"]: r for r in json.loads((ROOT / "docs/phase5-validation.json").read_bytes())["packages"]}
    baseline = json.loads((ROOT / "docs/sample-summary.json").read_bytes())["packages"]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="phase 5 sample root (read-only)")
    parser.add_argument("--exe", type=Path, required=True, help="wpe-tools.exe")
    parser.add_argument("--player", type=Path, required=True, help="path to the running Wallpaper Engine")
    parser.add_argument("--report", type=Path, required=True, help="new or resumable live JSON report")
    parser.add_argument("--samples", nargs="+", choices=sorted(refs))
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Live capture requires Windows")
    source = args.source.resolve(strict=True)
    player = args.player.resolve(strict=True)
    exe = args.exe.resolve(strict=True)
    if not player.is_file() or player.name.lower() not in ("wallpaper64.exe", "wallpaper32.exe"):
        parser.error("Specify the installed Wallpaper Engine executable")
    report = args.report.resolve()
    if (args.report.is_symlink() or report.suffix.lower() != ".json" or report.is_relative_to(source)
            or report.is_relative_to(player.parent)):
        parser.error("Write the JSON report outside the source and player directories")
    packages = sorted(source.rglob("scene.pkg"))
    require(len(packages) == len(baseline) == len(refs) == 31, "expected all 31 phase 5 samples")
    records = resume(report, refs)
    selected = set(args.samples or refs)
    pending = [(p, b) for p, b in zip(packages, baseline) if b["sample"] in selected - records.keys()]
    if not pending:
        print("All requested samples already verified.")
        return
    report.parent.mkdir(parents=True, exist_ok=True)
    ct.windll.kernel32.SetErrorMode(0x8003)
    window = ct.WinDLL("user32").FindWindowW
    window.argtypes = (wt.LPCWSTR, wt.LPCWSTR)
    window.restype = wt.HWND

    interrupted = False

    def interrupt(*_):
        nonlocal interrupted
        interrupted = True
        print("Finishing this sample and closing its preview before exiting.", flush=True)

    with ExitStack() as stack:
        stack.callback(signal.signal, signal.SIGINT, signal.signal(signal.SIGINT, interrupt))
        root = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=report.parent)))
        apis = {name: Session(stack, exe, player, source, root / name, name == "mcp")
                for name in ("cli", "mcp")}
        for package, ref in pending:
            if interrupted:
                break
            label = ref["sample"]
            print(label, "checking", flush=True)
            records[label] = verify_one(apis, window, package, ref, refs[label])
            checkpoint(report, records)
            print(label, "OK", len(records), "completed", flush=True)
    if interrupted:
        raise SystemExit(130)


if __name__ == "__main__":
    main()
