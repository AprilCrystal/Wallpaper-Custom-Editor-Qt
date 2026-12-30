# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Recover edited Scene and Video conversions through both interfaces without playing workshop code."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
from pathlib import Path
import subprocess
import tempfile
import time

from verify_canvas import Pair, identical, read_scene
from verify_particles import unchanged
from verify_videos import check_stream, make_clip
from probe_structure import require


class Sessions(Pair):
    def both(self, name, keys=None, **args):
        def request(i):
            params = args if keys is None else dict(args, key=keys[i])
            return dict(name=name, arguments=params)
        self.send(self.cli, request(0))
        left = json.loads(self.cli.stdout.readline())
        right = self.rpc("tools/call", **request(1))
        require("result" in left and not right["isError"], f"{name} failed: {left.get('error', '')}")
        require(json.loads(right["content"][0]["text"]) == right["structuredContent"], "MCP text mismatch")
        return left["result"], right["structuredContent"]

    def same(self, name, keys, **args):
        a, b = self.both(name, keys, **args)
        require(a == b, f"{name} mismatch")
        return a

    def point(self, reused):
        before = self("scene_status")
        a, b = self.both("recovery_save")
        keys = a.pop("key"), b.pop("key")
        require(a == b and a["reused"] == reused and len(a["assetSha256"]) == 64, "asset reuse")
        require(self("scene_status") == before, "backup changed history")
        return keys

    def reopen(self, keys):
        state = self.same("recovery_restore", keys, discard=True)
        require(state["dirty"] and not state["canUndo"] and not state["canRedo"], "not a new draft")
        return state

    def drop(self, keys):
        require(self.same("recovery_remove", keys, confirm=True)["removed"], "removal")

    def roots(self):
        return self.cli_root, self.mcp_root


def stamp(p):
    return p.stat().st_size, p.stat().st_mtime_ns


def configure(api, seconds=0):
    result = api("recovery_configure", directory=".", intervalSeconds=seconds)
    require(result["configured"] and not result["error"] and result["intervalSeconds"] == seconds, "config")


def scene(api, path, assets):
    original = stamp(path)
    raw = read_scene(path)[0]
    api("scene_open", input=str(path), discard=True)
    reference = api("asset_check", root=str(assets))
    first = api.point(False)
    i, ob = min(((i, o) for i, o in enumerate(raw["objects"]) if isinstance(o.get("name"), str)),
                key=lambda pair: bool(pair[1].get("locktransforms")))
    oid = ob["id"]
    locked = ob.get("locktransforms") is True
    if locked:
        api("layer_lock", id=oid, locked=False)
    ob["name"] = "恢复 · Test 🦋"
    api("scene_set", id=oid, path="/name", value=ob["name"])
    if locked:
        api("layer_lock", id=oid, locked=True)
    edited = api.point(True)
    checks = api.same("recovery_check", edited, root=str(assets))
    require(checks["verified"] and all(checks[k] == reference[k] for k in
            ["missingAssets", "parseErrors", "resolutionCounts", "particleCheck", "rigCheck"]), "resources changed")
    api.reopen(first)
    api("scene_save", output="copy.pkg")
    for base in api.roots():
        identical(path, base/"copy.pkg")
        (base/"copy.pkg").unlink()
    api.drop(first)
    api.reopen(edited)
    api.drop(edited)
    require(api("scene_get", id=oid)["value"] == ob, "snapshot edit")
    api("layer_lock", id=oid, locked=not locked)
    require(api("scene_undo")["dirty"] and api("scene_redo")["dirty"], "restored document history")
    api("scene_undo")
    api("scene_save", output="result.pkg")
    a, b = (root/"result.pkg" for root in api.roots())
    identical(a, b)
    count = unchanged(path, a, raw, [["objects", i, "name"]], set())
    api("scene_open", input="result.pkg")
    require(api("scene_get", id=oid)["value"] == ob, "saved edit")
    api("scene_close")
    a.unlink()
    b.unlink()
    require(stamp(path) == original, "source changed")
    return count


def video(api, project, assets):
    movie = project.parent/json.loads(project.read_bytes())["file"]
    original = stamp(project), stamp(movie)
    obj = api("scene_open", input=str(project), discard=True)["videoLayer"]
    oid = obj["id"]
    api("effect_add", id=oid, name="opacity", root=str(assets))
    api("component_add", name="audio-bars", root=str(assets))
    api("canvas_transform", id=oid, rotation=7, scaleX=.85, scaleY=.85)
    image = dict(id=oid, timeMs=250, maxEdge=256, metadataOnly=True)
    before = api("layer_preview", **image)
    keys = api.point(False)
    api("scene_close", discard=True)
    require(api.reopen(keys)["objects"] == 2, "lost layer")
    api.drop(keys)
    require(api("layer_preview", **image)["rgbaSha256"] == before["rgbaSha256"], "video seek changed")
    layer = api("scene_get", id=oid)["value"]
    require(len(layer["effects"]) == 1 and float(layer["scale"].split()[0]) == .85, "lost video edit")
    api("project_export", output="restored", preview=False)
    identical(api.cli_root/"restored/scene.pkg", api.mcp_root/"restored/scene.pkg")
    for root in api.roots():
        check_stream(movie, root/"restored/scene.pkg", obj)
    api("scene_open", input="restored/project.json", discard=True)
    require(api("scene_get", id=oid)["value"] == layer, "video export mismatch")
    api("scene_close")
    require((stamp(project), stamp(movie)) == original, "video source changed")
    return obj["bytes"]

def kill_test_children_and_reconnect(api, stack, exe):
    # Only these stdin-driven children were created by this test. Never
    # enumerate, send input to, or stop a running GUI or player.
    for child in (api.cli, api.mcp):
        require(child.poll() is None and Path(child.args[0]) == exe, "unexpected child")
        child.terminate()
        child.wait(timeout=15)

    def launch(base, *args):
        p = stack.enter_context(subprocess.Popen([exe, *args], cwd=base, stdin=subprocess.PIPE,
                                                 stdout=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW))
        stack.callback(p.stdin.close)
        return p

    api.cli = launch(api.cli_root, "session")
    api.mcp = launch(api.mcp_root, "mcp", "--root", api.mcp_root)
    api.rpc("initialize", protocolVersion="2025-11-25", capabilities={}, clientInfo=dict(name="recovery", version="1"))
    api.send(api.mcp, dict(jsonrpc="2.0", method="notifications/initialized"))


def interrupt(api, stack, exe, base):
    configure(api, 5)
    api("scene_new", title="Interrupted", width=640, height=360, background="#425165")
    movie = make_clip(exe, base)
    video_layer = api("video_import", path=str(movie))
    text = api("text_create", text="Original")["id"]
    manual = api.point(False)
    origin = movie.read_bytes()
    movie.unlink()  # Only the clip created above, in the test's own temporary directory.
    for revision in range(3):
        api("scene_set", id=text, path="/text", value=f"Draft {revision}")
        deadline = time.monotonic()+20
        while True:
            rows = api.both("recovery_status")
            require(not any(row["error"] for row in rows), "background save failed")
            if all(not row["saving"] and not row["pending"] for row in rows):
                break
            require(time.monotonic()<deadline, "autosave timeout")
            time.sleep(.15)
    listed = [s["checkpoints"] for s in api.both("recovery_list")]
    for row, key, output in zip(listed, manual, api.roots()):
        require(len(row) == 3 and sum(bool(i["automatic"]) for i in row) == 2, "rotation")
        require(all(i["current"] and not i["active"] for i in row) and row[-1]["key"] == key, "manual retention")
        folder = output/".wpe-local-v1"/key[:32]
        require(len(list(folder.glob("*.assets"))) == 1, "media copied on text change")
        (folder/"interrupted.part").write_bytes(b"incomplete")
    kill_test_children_and_reconnect(api, stack, exe)
    configure(api)
    views = [s["checkpoints"] for s in api.both("recovery_list")]
    for old, recovered in zip(listed, views):
        require([{**v, "current":False} for v in old] == recovered, "stale session lock")
    newest, previous = [tuple(v[n]["key"] for v in views) for n in (0, 1)]
    api.reopen(newest)
    require(api("scene_get", id=text, path="/text")["value"] == "Draft 2", "latest checkpoint not restored")
    api("scene_save", output="with-video.pkg")
    movie.write_bytes(origin)
    for root in api.roots():
        check_stream(movie, root/"with-video.pkg", video_layer)
    api.reopen(previous)
    require(api("scene_get", id=text, path="/text")["value"] == "Draft 1", "fallback not restored")
    api.reopen(manual)
    require(api("scene_get", id=text, path="/text")["value"] == "Original", "lost manual checkpoint")
    for pair in (newest, previous, manual):
        api.drop(pair)
    require(not api("recovery_list")["checkpoints"], "unpublished partial became available")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("exe", "source", "assets", "report"):
        parser.add_argument("--"+arg, required=True, type=Path)
    parser.add_argument("--scope", choices=["all", "interrupt", "scene", "video"], default="all")
    args = parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    exe, source, assets = [p.resolve(strict=True) for p in (args.exe, args.source, args.assets)]
    require(not args.report.is_symlink() and args.report.suffix == ".json" and not any(
            args.report.resolve().is_relative_to(p) for p in (source, assets.parent)), "independent report required")
    results = Counter()
    if args.scope in ("all", "interrupt"):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            work = Path(tmp)
            interrupt(Sessions(stack, exe, work, work), stack, exe, work)
        results["interruptedSessions"] = 2
        print("CLI and MCP interruption, rotation, manual and automatic recovery OK", flush=True)
    if args.scope in ("all", "scene"):
        paths = sorted(source.glob("*/scene.pkg"))
        require(len(paths) == 31, "expected 31 Scene packages")
        for i, file in enumerate(paths, 1):
            with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
                api = Sessions(stack, exe, Path(tmp), source, assets)
                configure(api)
                kept = scene(api, file, assets)
            results.update(scenes=1, preserved=kept)
            print(f"S{i:02} {kept} preserved", flush=True)
    if args.scope in ("all", "video"):
        paths = [p for p in sorted(source.glob("*/project.json"))
                 if json.loads(p.read_bytes()).get("type","").lower()=="video"]
        require(len(paths) == 15, "expected 15 Video projects")
        for i, file in enumerate(paths, 1):
            with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
                api = Sessions(stack, exe, Path(tmp), source, assets)
                configure(api)
                size = video(api, file, assets)
            results.update(videos=1, movieBytes=size)
            print(f"V{i:02} {size} bytes", flush=True)
    args.report.write_text(json.dumps(results, indent=2)+"\n", encoding="utf-8")
    print(dict(results))


if __name__ == "__main__":
    main()
