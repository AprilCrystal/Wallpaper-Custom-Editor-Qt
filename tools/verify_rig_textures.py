# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Retexture every local puppet layer. Check private copies and all non-edit bytes."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
from pathlib import Path
import struct
import tempfile

from PIL import Image

from verify_rigs import Pair, entries, identical, index, outside, require, take, unchanged


def material_files(path):
    with path.open("rb") as f:
        _, base, table = index(f, path.stat().st_size)
        materials = {}
        for key, (offset, size) in table.items():
            if key.startswith("materials/") and key.endswith(".json"):
                f.seek(base + offset)
                materials[key] = take(f, size)
        return materials


def relink(data, before, after):
    result = bytearray(data)
    old = before["material"].encode()
    new = after["material"].encode()
    require(data[21:21+len(old)+1] == old+b"\0", "source material")
    for name in before["sections"]:
        field = data.index(name.encode()+b"\0")+9
        end = struct.unpack_from("<I", data, field)[0]
        struct.pack_into("<I", result, field, end+len(new)-len(old))
    result[21:21+len(old)] = new
    return result


def corpus(api, source, assets):
    stats = Counter()
    for root in (api.cli_root, api.mcp_root):
        Image.new("RGBA", (78, 46), "#1224eec1").save(root/"replacement.png")
    for seq, path in enumerate(sorted(source.glob("*/scene.pkg")), 1):
        original = path.stat()
        raw = entries(path)
        scene = json.loads(raw["scene.json"])
        api("scene_open", input=str(path), discard=True)
        saved, additions, ranges = {}, set(), []
        stats["scenes"] += 1
        for idx, obj in enumerate(scene["objects"]):
            desc = obj.get("image")
            if not isinstance(desc, str) or b'"puppet"' not in raw.get(desc, b""):
                continue
            oid = obj["id"]
            before = api("rig_get", id=oid)
            args = dict(id=oid, path="replacement.png")
            api("layer_lock", id=oid, locked=True)
            api("media_replace", **args, fail=True)
            api("scene_undo")
            require(api("rig_get", id=oid) == before, "locked layer changed")
            output = api("media_replace", **args)
            require(output["preservedRig"] and output["previousModel"] == desc, "model replaced")
            after = api("rig_get", id=oid)
            require({**before, **{k: after[k] for k in ("file", "image", "material", "signature", "sha256")}}
                    == after, "mesh, pose or clips changed")
            require((output["model"], output["material"], output["puppet"]) ==
                    (after["image"], after["material"], after["file"]), "resource mismatch")
            api("scene_undo")
            require(api("rig_get", id=oid) == before, "undo lost model")
            api("scene_redo")
            require(api("rig_get", id=oid) == after, "redo lost model")
            obj["image"] = output["model"]
            ranges.append(["objects", idx, "image"])
            additions.update(output[k] for k in ("model", "material", "texture", "puppet"))
            saved[oid] = before, after, output["texture"]
            stats["layers"] += 1
            stats["instances"] += len(before["instances"])
        if not saved:
            continue
        stats["withModels"] += 1
        require(len(additions) == 4*len(saved), "shared replacement")
        api("scene_save", output="new.pkg")
        packed = api.cli_root/"new.pkg"
        identical(packed, api.mcp_root/"new.pkg")
        stats["assetsPreserved"] += unchanged(path, packed, scene, ranges, additions)
        new = entries(packed)
        old_materials, new_materials = material_files(path), material_files(packed)
        api("scene_open", input="new.pkg")
        report = api("asset_check", root=str(assets))["rigCheck"]
        require(report["ready"] and report["instances"] == len(saved), "unresolved dependency")
        for oid, (old, after, tex) in saved.items():
            require(new[after["file"]] == relink(raw[old["file"]], old, after), "unexpected model byte")
            mask = [["puppet"], ["material"]]
            require(outside(raw[old["image"]], mask) == outside(new[after["image"]], mask), "model metadata")
            mask = [["passes", 0, "textures", 0]]
            material = new_materials[after["material"]]
            require(outside(old_materials[old["material"]], mask) == outside(material, mask), "material metadata")
            stem = json.loads(material)["passes"][0]["textures"][0]
            require(tex == "materials/"+stem+".tex", "wrong texture reference")
            require(api("rig_get", id=oid) == after, "reopen")
            preview = api("layer_preview", id=oid, metadataOnly=True)
            require((preview["width"], preview["height"]) == (78, 46), "stale picture")
        api("scene_close")
        packed.unlink()
        (api.mcp_root/"new.pkg").unlink()
        require((original.st_size, original.st_mtime_ns) == (path.stat().st_size, path.stat().st_mtime_ns),
                "source touched")
        print(f"S{seq:02}: {len(saved)} isolated replacements", flush=True)
    require((stats["scenes"], stats["withModels"], stats["layers"], stats["instances"]) == (31, 10, 45, 51),
            "unexpected sample count")
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "source", "assets", "report"):
        parser.add_argument("--"+key, type=Path, required=True)
    options = parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        api = Pair(stack, options.exe.resolve(), Path(folder), options.source.resolve(), options.assets.resolve())
        stats = corpus(api, options.source.resolve(), options.assets.resolve())
    options.report.write_text(json.dumps(stats, indent=2)+"\n", encoding="utf-8")
    print(dict(stats))
