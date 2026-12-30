# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compare all local puppet meshes and clips with their original bytes, then edit, undo and reopen."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import math
from pathlib import Path
import struct
import tempfile

from probe_structure import index, require, take
from verify_canvas import Pair, identical
from verify_particles import unchanged
from verify_timeline import outside


def entries(path):
    with path.open("rb") as f:
        _, base, items = index(f, path.stat().st_size)
        result = {}
        for k, (pos, size) in items.items():
            if k == "scene.json" or k.startswith("models/") and k.endswith((".json", ".mdl")):
                f.seek(base + pos)
                result[k] = take(f, size)
        return result


def unpack(src, pos, fmt="I"):
    return struct.unpack_from("<"+fmt, src, pos)


def near(left, right):
    require(len(left) == len(right) and all(math.isclose(x, y, rel_tol=1e-5, abs_tol=.0001)
            for x, y in zip(left, right)), "vector mismatch")


def geometry(api, raw, info, counts):
    # Independently address the one-mesh layout of the local corpus.
    meta = raw.index(0, 21)+1
    require(raw[21:meta-1].decode() == info["material"], "MDL material")
    fmt, n = unpack(raw, meta+28, "II")
    stride = 48 if fmt == 15 else 80
    require(fmt in (15, 0x180000f) and n == stride*info["vertices"], "vertex stride")
    start = meta+36
    length, = unpack(raw, start+n)
    require(length == info["triangles"]*6, "index bytes")
    i = j = 0
    while i < info["vertices"] or j < info["triangles"]:
        page = api("rig_mesh", id=info["id"], start=i, triangleStart=j, limit=512)
        for v in page["vertices"]:
            offset = start+i*stride
            require(v["index"] == i, "vertex index")
            near(v["position"], unpack(raw, offset, "3f"))
            near(v["position"], v["deformed"])
            near(v["uv"], unpack(raw, offset+stride-8, "2f"))
            if stride == 80:
                require(tuple(v["bones"]) == unpack(raw, offset+40, "4I"), "bone slots")
                near(v["weights"], unpack(raw, offset+56, "4f"))
            else:
                require(not v["bones"] and not v["weights"], "fabricated weights")
            i += 1
        for tri in page["triangles"]:
            require(tuple(tri) == unpack(raw, start+n+4+j*6, "3H"), "triangle index")
            j += 1
        require((i, j) == (page["nextVertex"], page["nextTriangle"]) and
                (page["vertices"] or page["triangles"]), "page advance")
    counts["vertices"] += i
    counts["triangles"] += j
    counts["weighted"] += i if stride == 80 else 0
    return start


def motions(api, raw, info, counts):
    # Locate known test sections directly, without the product parser or its offsets.
    bones = info["bones"]
    if not bones:
        require(b"MDLS" not in raw, "missing skeleton")
        return
    p = raw.index(b"MDLS")+13
    require(len(bones) == unpack(raw, p)[0], "bone count")
    p += 4
    for b in bones:
        name_end = raw.index(0, p)
        require(raw[p:name_end].decode() == b["name"], "bone name")
        p = name_end+1
        require(unpack(raw, p, "IiI") == (b["type"], b["parent"], 64), "bone header")
        near(b["bind"], unpack(raw, p+12, "16f"))
        p = raw.index(0, p+76)+1
    counts["bones"] += len(bones)
    clips = info["clips"]
    if not clips:
        require(b"MDLA" not in raw, "missing motions")
        return
    p = raw.index(b"MDLA")
    v = int(raw[p+4:p+8])
    end, count = unpack(raw, p+9, "2I")
    require(len(clips) == count, "motion count")
    p += 17
    first = None
    for c in clips:
        require(unpack(raw, p, "Q")[0] == c["id"], "clip id")
        p += 8
        for key in ("name", "mode"):
            q = raw.index(0, p)
            require(raw[p:q].decode() == c[key], key)
            p = q+1
        fps, length, flags, n = unpack(raw, p, "fIII")
        require((fps, length, flags, n) == (c["fps"], c["lastFrame"], 0, len(bones)), "clip settings")
        p += 16
        original = {}
        for frame in sorted({0, length//2, length}):
            original[frame] = api("rig_pose", id=info["id"], clip=c["id"], frame=frame)["bones"]
        for b in range(n):
            size = (length+1)*36
            require(unpack(raw, p, "2I") == (0, size), "track size")
            p += 8
            if first is None:
                first = p
            for f, pose in original.items():
                expected = unpack(raw, p+f*36, "9f")
                near(pose[b]["translation"], expected[:3])
                near(pose[b]["angles"], [math.degrees(x) for x in expected[3:6]])
                near(pose[b]["scale"], expected[6:])
                counts["posesCompared"] += 1
            p += size
            counts["samples"] += length+1
            counts["tracks"] += 1
        require(unpack(raw, p)[0] == 0, "unexpected texture curves")
        p += 4
        curves = raw[p]
        p += 1
        if curves:
            for _ in bones:
                p += 8+unpack(raw, p+4)[0]
        require(raw[p] == 0, "unexpected morph curves")
        p += 25
        if v == 6:
            require(raw[p] == 0, "unexpected extra curves")
            p += 1
        require(unpack(raw, p)[0] == 0, "unexpected events")
        p += 4
    require(p == end, "motion end")
    counts["clips"] += len(clips)
    return first


def corpus(api, source, assets):
    stats = Counter()
    paths = sorted(source.glob("*/scene.pkg"))
    require(len(paths) == 31, "expected 31 Scene packages")
    for seq, path in enumerate(paths, 1):
        original = path.stat()
        raw = entries(path)
        scene = json.loads(raw["scene.json"])
        names = {k: json.loads(v)["puppet"] for k, v in raw.items()
                 if k.startswith("models/") and k.endswith(".json") and b'"puppet"' in v}
        api("scene_open", input=str(path), discard=True)
        visible = api("rig_list", root=str(assets))
        objects = [(idx, ob) for idx, ob in enumerate(scene["objects"])
                   if isinstance(ob.get("image"), str) and ob["image"] in names]
        require(not visible["issues"] and [v["id"] for v in visible["layers"]] ==
                [o["id"] for idx, o in objects], "wrong rig list")
        stats["scenes"] += 1
        if not objects:
            continue
        stats["withModels"] += 1
        saved, touched, new_files, ranges = {}, {}, set(), []
        for idx, obj in objects:
            oid = obj["id"]
            before = api("rig_get", id=oid)
            desc = obj["image"]
            file = names[desc]
            data = raw[file]
            require(before["file"] == file and before["sha256"] == sha256(data).hexdigest(), "source mismatch")
            require(before["instances"] == obj.get("animationlayers", []), "instance data")
            stats["layers"] += 1
            stats["instances"] += len(before["instances"])
            if file not in touched:
                offsets = geometry(api, data, before, stats), motions(api, data, before, stats)
                touched[file] = offsets
                stats["models"] += 1
                shot = dict(id=oid, root=str(assets), width=480, height=320, metadataOnly=True)
                ref = api("rig_preview", **shot)
                require(ref["texture"] and ref["renderWidth"] == 480 and ref["renderHeight"] == 320, "UV sheet")
                stats["textureSheets"] += 1
                if before["bones"]:
                    tint = api("rig_preview", **shot, weights=True, bone=0)
                    require(tint["rgbaSha256"] != ref["rgbaSha256"], "invisible weights")
                    stats["weightSheets"] += 1
                if before["clips"]:
                    clip = before["clips"][0]
                    api("rig_preview", **shot, clip=clip["id"], frame=clip["lastFrame"]//2, theme="light")
                    stats["motionSheets"] += 1
            else:
                stats["shared"] += 1
            start, pose = touched[file]
            # Distinct edits for every user of the same mesh.
            x = unpack(data, start, "f")[0]+(1+idx)*.125
            edited = bytearray(data)
            struct.pack_into("<f", edited, start, x)
            steps = [dict(op="vertex", index=0, x=x)]
            if before["bones"]:
                struct.pack_into("<4I4f", edited, start+40, 0, 0, 0, 0, 1, 0, 0, 0)
                steps.append(dict(op="weights", index=0, influences=[dict(bone=0, weight=1)]))
            if pose is not None:
                y = unpack(data, pose+4, "f")[0]+2.5
                struct.pack_into("<f", edited, pose+4, y)
                steps.append(dict(op="frame", clip=before["clips"][0]["id"], bone=0, frame=0, y=y))
            for row, instance in enumerate(obj.get("animationlayers", [])):
                values = {}
                for key in ("rate", "visible"):
                    old = instance[key]
                    wrapped = isinstance(old, dict)
                    val = old["value"] if wrapped else old
                    new = (1.25 if val != 1.25 else .75) if key == "rate" else not val
                    values[key] = new
                    path_to = ["objects", idx, "animationlayers", row, key]
                    if wrapped:
                        old["value"] = new
                        path_to.append("value")
                        stats["bindings"] += 1
                    else:
                        instance[key] = new
                    ranges.append(path_to)
                steps.append(dict(op="play", instance=instance["id"], **values))
            args = dict(id=oid, steps=steps, expected=before["signature"])
            check = api("rig_edit", **args, validateOnly=True)
            require(not check["changed"] and check["wouldChange"] and
                    api("rig_get", id=oid) == before, "validation changed the layer")
            result = api("rig_edit", **args)
            require(result["changed"] and result["sha256"] == sha256(edited).hexdigest(), "unexpected MDL write")
            api("rig_edit", **args, fail=True)
            after = api("rig_get", id=oid)
            require(after["instances"] == obj.get("animationlayers", []), "playback defaults or wrappers")
            api("scene_undo")
            require(api("rig_get", id=oid) == before, "undo")
            api("scene_redo")
            require(api("rig_get", id=oid) == after, "redo")
            obj["image"] = after["image"]
            ranges.append(["objects", idx, "image"])
            new_files.update((after["image"], after["file"]))
            saved[oid] = after, edited, desc
        output = f"rig-{seq}.pkg"
        api("scene_save", output=output)
        packed = api.cli_root/output
        identical(packed, api.mcp_root/output)
        new = entries(packed)
        stats["assetsPreserved"] += unchanged(path, packed, scene, ranges, new_files)
        api("scene_open", input=output)
        preflight = api("asset_check", root=str(assets))["rigCheck"]
        require(preflight["ready"] and preflight["instances"] == len(saved), f"private rig graph: {preflight}")
        for oid, (after, binary, desc) in saved.items():
            require(new[after["file"]] == binary, "modified unrelated MDL bytes")
            model = new[after["image"]]
            require(outside(raw[desc], [["puppet"]]) == outside(model, [["puppet"]]), "model JSON changed")
            require(json.loads(model)["puppet"] == after["file"], "incorrect fork")
            require(api("rig_get", id=oid) == after, "reopen")
        api("scene_close")
        packed.unlink()
        (api.mcp_root/output).unlink()
        require((original.st_size, original.st_mtime_ns) == (path.stat().st_size, path.stat().st_mtime_ns), "source touched")
        print(f"S{seq:02}: {len(objects)} layers, {len(touched)} models", flush=True)
    for key, n in {"withModels":10, "layers":45, "models":38, "bones":263, "weighted":20401, "vertices":20695,
                   "triangles":36409, "clips":51, "tracks":459, "samples":130144, "instances":51, "bindings":22}.items():
        require(stats[key] == n, f"{key}: {stats[key]} instead of {n}")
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
