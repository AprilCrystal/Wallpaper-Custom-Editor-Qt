"""Offline particle dependency checks. Never launches a player, even on errors."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
from contextlib import ExitStack
from pathlib import Path
import argparse
import ctypes
import json
import os
import tempfile

from verify_canvas import Pair, read_scene
from probe_structure import require


def manifest(api, library):
    api("scene_new", title="Index", width=320, height=180, background="#000000", discard=True)
    api("project_export", output="loose", format="loose", preview=False)
    entry = "particles/fixture.json"
    for root in (api.cli_root, api.mcp_root):
        path = root / "loose/scene.json"
        scene = json.loads(path.read_bytes())
        scene["objects"] = [dict(id=1, name="Test", particle=entry, origin="160 90 0")]
        path.write_text(json.dumps(scene), encoding="utf8")
        fixture = path.parent / entry
        fixture.parent.mkdir()
        fixture.write_bytes(b'{"material":"materials/test.json"}')
        (path.parent / "materials").mkdir()
        (path.parent / "materials/test.json").write_bytes(b'{"passes":[{"textures":[]}]}')
    for i, link in enumerate((entry, "materials/test.json", "")):
        api("scene_open", input="loose/project.json", discard=True)
        before = api("scene_status")
        report = api("asset_check", root=str(library))["particleCheck"]
        require(report["ready"] == (i == 2) and report.get("path", "") == link, f"manifest {i} {report}")
        require(before == api("scene_status"), "resource check changed document")
        api("project_export", output=f"check{i}", format="loose", preview=False)
        for root in (api.cli_root, api.mcp_root):
            confirm = root / f"check{i}"
            require((confirm/entry).exists() == (i > 0), "unindexed particle leak")
            require((confirm/"materials/test.json").exists() == (i > 1), "unindexed material leak")
            if link:
                path = root / "loose/wpe-package.json"
                index = json.loads(path.read_bytes())
                index["entries"].append(link)
                path.write_text(json.dumps(index), encoding="utf8")
    api("scene_close")


def check(args):
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        blank = root / "empty"
        blank.mkdir()
        api = Pair(stack, args.exe.resolve(), root, args.source, args.assets, blank)
        manifest(api, blank)
        totals = dict(scenes=0, instances=0, systems=0, materials=0, textures=0, manifestStates=3)
        for i, pkg in enumerate(sorted(args.source.glob("*/scene.pkg")), 1):
            api("scene_open", input=str(pkg), discard=True)
            before = api("scene_status")
            original = read_scene(pkg)[0]
            instances = sum("particle" in layer for layer in original["objects"])
            result = api("asset_check", root=str(args.assets))["particleCheck"]
            require(result["ready"] and result["instances"] == instances, f"S{i:02d}: {result}")
            for key in ("instances", "systems", "materials", "textures"):
                totals[key] += result[key]
            totals["scenes"] += 1
            require(before == api("scene_status"), "check changed history")
            api("scene_close")
        require((totals["scenes"],totals["instances"],totals["systems"]) == (31,119,115), "sample set")
        return totals


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("source","assets","exe","report"):
        parser.add_argument("--"+arg, type=Path, required=True)
    args = parser.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    report = args.report.resolve()
    require(not args.report.is_symlink() and report.suffix == ".json" and
            not report.is_relative_to(args.assets.resolve().parent) and
            not report.is_relative_to(args.source.resolve()), "separate report path required")
    summary = check(args)
    report.write_text(json.dumps(summary, indent=2)+"\n", encoding="utf8")
    print(summary)
