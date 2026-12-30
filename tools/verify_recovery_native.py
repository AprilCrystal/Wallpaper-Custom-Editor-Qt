# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise recovery without the source and opt in to testing three generated meshes on a live player."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile

from verify_live import Session, require
from verify_rig_create_native import prepare, measure, validate_measurement
from verify_canvas import read_scene
from verify_particles import unchanged


def recover(api, assets):
    api("recovery_configure", directory=".", intervalSeconds=0)
    source = prepare(api, assets, replace=True)
    original = api.root / "grid"
    known = read_scene(original / "scene.pkg")[0]
    name = "Recovered grid"
    api("scene_set", id=3, path="/name", value=name)
    point = api("recovery_save")
    api("scene_close", discard=True)
    moved = api.root / "relocated"
    original.rename(moved)
    key = point["key"]
    row, = api("recovery_list")["checkpoints"]
    require(row["sourceState"] == "unavailable" and row["key"] == key, "original still available")
    check = api("recovery_check", key=key, root=str(assets))
    require(check["verified"] and check["rigCheck"]["ready"] and check["rigCheck"]["instances"] == 3
            and not check["missingAssets"] and not check["parseErrors"], "invalid backup")
    state = api("recovery_restore", key=key)
    require(state["dirty"] and not state["canUndo"], "expected a new independent document")
    require(api("recovery_remove", key=key, confirm=True)["removed"], "unable to remove checkpoint")
    api("project_export", output="reopened", preview=False)
    copy = api.root / "reopened/scene.pkg"
    known["objects"][2]["name"] = name
    count = unchanged(moved / "scene.pkg", copy, known, [["objects", 2, "name"]], set())
    require(count == check["resources"] and sha256((moved / "scene.pkg").read_bytes()).hexdigest() == source,
            "unexpected source or asset count")
    api("scene_open", input="reopened/project.json", discard=True)
    info = api("asset_check", root=str(assets))
    require(info["rigCheck"] == check["rigCheck"] and not info["issues"] and
            not info["counts"]["blocked"] and not info["counts"]["missing"], "invalid native input")
    return dict(assets=count, sha256=sha256(copy.read_bytes()).hexdigest(),
                backupSha256=point["assetSha256"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "assets", "report"):
        parser.add_argument("--"+name, type=Path, required=True)
    parser.add_argument("--player", type=Path)
    args = parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    results = {}
    with tempfile.TemporaryDirectory() as directory:
        for mode in ("cli", "mcp"):
            with ExitStack() as stack:
                api = Session(stack, args.exe.resolve(), args.player.resolve() if args.player else None,
                              args.assets.resolve(), Path(directory)/mode, mode == "mcp")
                result = recover(api, args.assets.resolve())
                if mode == "mcp":
                    require(all(results["cli"][k] == v for k, v in result.items()), "different exports")
                if args.player:
                    result.update(measure(api, replace=True))
                    validate_measurement(result)
                results[mode] = result
                print(mode, result, flush=True)
                args.report.write_text(json.dumps(results, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
