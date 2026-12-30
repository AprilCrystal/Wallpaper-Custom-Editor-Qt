# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Measure a two-joint puppet using an isolated texture and independent triangle coverage."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import struct
import tempfile
import time

import numpy as np
from PIL import Image

from verify_component_pixels import capture
from verify_live import Session, require
from verify_rigs import entries, unpack

WIDTH, HEIGHT = 960, 420
MESH = "558c45a8d17cf0e1fb9349a8bcb869b28fad0e9b44e4d037464b7af88342aa04"


def mesh(source):
    # Only use this reviewed 19 KiB binary. Never import a workshop script,
    # material, shader, transform, event, texture or project setting.
    for pkg in sorted(source.glob("*/scene.pkg")):
        for name, data in entries(pkg).items():
            if name.endswith(".mdl") and sha256(data).hexdigest() == MESH:
                return data
    raise RuntimeError("Expected local S11 two-joint model not found")


def write(path, obj):
    path.write_text(json.dumps(obj, separators=(",", ":")), encoding="utf-8")


def source_project(api, binary):
    api("scene_new", title="Rig", width=WIDTH, height=HEIGHT, background="#000000", discard=True)
    Image.new("RGB", (650, 650), (229, 226, 139)).save(api.root/"solid.png")
    a = api("image_import", path="solid.png", name="Triangle")
    api("project_export", output="base", preview=False)
    api("pkg_unpack", input="base/scene.pkg", output="work")
    work = api.root/"work"
    files = work/"files"
    manifest = json.loads((work/"wpe-package.json").read_bytes())
    scene = json.loads((files/"scene.json").read_bytes())
    image, = scene["objects"]
    material = binary[21:binary.index(0, 21)].decode()
    require(material == "materials/C2.json", "unknown material")
    (files/material).write_bytes((files/a["material"]).read_bytes())
    require(json.loads((files/material).read_bytes())["passes"][0]["shader"] == "genericimage4",
            "unexpected source shader")
    write(files/a["model"], dict(autosize=True, material=material, puppet="models/test.mdl"))
    (files/"models/test.mdl").write_bytes(binary)
    manifest["entries"].extend([material, "models/test.mdl"])
    write(work/"wpe-package.json", manifest)
    objects = [dict(image, id=i+1, origin=f"{i*320+374} 210 0", scale="1 1 1", name=label)
               for i, label in enumerate(["Bind", "Pose", "Motion"])]
    write(files/"scene.json", dict(scene, objects=objects))
    dest = api.root/"input"
    dest.mkdir()
    project = json.loads((api.root/"base/project.json").read_bytes())
    require(project["general"]["properties"] == {}, "missing properties")
    write(dest/"project.json", project)
    api("pkg_pack", input="work", output="input/scene.pkg")
    api("scene_open", input="input/project.json", discard=True)
    return dest


def steps(info, points, which):
    motion, = info["clips"]
    require(motion["lastFrame"] == 120 and motion["id"] == 1165 and motion["mode"] == "loop"
            and motion["events"] == 0 and len(info["bones"]) == 2, "unexpected motion data")
    require(not any(b["simulation"] for b in info["bones"]), "unexpected simulation")
    cid = motion["id"]
    edits = [dict(op="attach", clip=cid, name="Movement"), dict(op="clip", clip=cid, fps=60)]
    if which == 2:
        for i, (x, y) in enumerate(points):
            # Pull the upper outline a little to the right. Replace all
            # influence slots, giving the left side a different joint.
            edits.append(dict(op="vertex", index=i, x=x+.1*y))
            edits.append(dict(op="weights", index=i, influences=[dict(bone=int(x < -210), weight=1)]))
    for f in range(121):
        # Two long stationary plateaus and two known linear transitions.
        dx = float(np.interp(f, [0, 20, 50, 80, 110, 120], [-36, -36, 36, 36, -36, -36]))
        for b in info["bones"]:
            child = b["index"] == 1
            x, y = b["bind"][12:14]
            if which == 2:
                x += 8 if child else 15
                y += 38 if child else -12
            elif not child:
                x += dx
            edits.append(dict(op="frame", clip=cid, bone=b["index"], frame=f, x=x, y=y,
                              angle=0, scaleX=1, scaleY=1))
    return edits


def reference(data):
    first = data.index(0, 21)+37
    n, = unpack(data, first-4)
    points = np.array([p[:2] for p in struct.iter_unpack("<10f4I6f", data[first:first+n])])
    length, = unpack(data, first+n)
    triangles = np.frombuffer(data, dtype="<u2", count=length//2, offset=first+n+4).reshape(-1, 3)
    require(points.shape == (113, 2) and triangles.shape == (200, 3), "unexpected geometry")
    edited = points.copy()
    left = points[:, 0] < -210
    edited[:, 0] += .1*points[:, 1]+15+8*left
    edited[:, 1] += -12+38*left
    return points, edited, triangles


def prepare(api, assets, data):
    source_project(api, data)
    points, edited, faces = reference(data)
    for layer in (2, 3):
        state = api("rig_get", id=layer)
        require(state["sha256"] == MESH and not state["instances"], "shared model was modified")
        change = steps(state, points, layer)
        r = api("rig_edit", id=layer, steps=change, expected=state["signature"])
        require(r["changed"] and len(r["instances"]) == 1, "could not attach motion")
    api("project_export", output="probe", preview=False)
    file = api.root/"probe/scene.pkg"
    bundle = entries(file)
    scene = json.loads(bundle["scene.json"])
    require(len(scene["objects"]) == 3 and b"script" not in bundle["scene.json"], "unexpected layers")
    api("scene_open", input="probe/project.json", discard=True)
    report = api("asset_check", root=str(assets))
    require(not report["issues"] and not report["counts"]["missing"] and not report["counts"]["blocked"],
            "unresolved native resources")
    require(api("rig_get", id=1)["sha256"] == MESH, "rest mesh changed")
    for layer, frame, expected in ((2, 0, edited), (2, 120, edited), (3, 15, points - [36, 0]),
                                   (3, 35, points), (3, 65, points + [36, 0])):
        page = api("rig_mesh", id=layer, clip=1165, frame=frame)
        vertices = np.array([p["deformed"][:2] for p in page["vertices"]])
        require(np.max(np.abs(vertices-expected)) < .001, "edited model prediction")
        require(np.array_equal(page["triangles"], faces), "triangle order")
    return sha256(file.read_bytes()).hexdigest()


def mask(points, faces):
    # Binary triangle coverage at physical pixel centers. Independent of Qt.
    result = np.zeros((HEIGHT, 320), dtype=bool)
    screen = points*[1, -1]+[374, 210]
    for tri in faces:
        p = screen[tri]
        x0, y0 = np.floor(p.min(axis=0)).astype(int)
        x1, y1 = np.ceil(p.max(axis=0)).astype(int)
        require(0 <= x0 <= x1 <= 320 and 0 <= y0 <= y1 <= HEIGHT, "outside control region")
        y, x = np.mgrid[y0:y1, x0:x1]+.5
        edges = [(x-a[0])*(b[1]-a[1])-(y-a[1])*(b[0]-a[0]) for a, b in zip(p, np.roll(p, 1, axis=0))]
        result[y0:y1, x0:x1] |= (np.min(edges, axis=0) >= 0) | (np.max(edges, axis=0) <= 0)
    return result


def center(m):
    y, x = np.nonzero(m)
    return np.array([x.mean(), y.mean()])


def score(m, ref):
    return float((m & ref).sum()/(m | ref).sum()), float(np.linalg.norm(center(m)-center(ref)))


def live(api, data):
    points, edited, faces = reference(data)
    bind, fixed = mask(points, faces), mask(edited, faces)
    base = center(bind)
    frames = []
    try:
        api("native_start", width=WIDTH, height=HEIGHT)
        due = time.perf_counter()+12
        while time.perf_counter() < due:
            img = np.asarray(capture(api).convert("RGB"))
            require(img.shape == (HEIGHT, WIDTH, 3), "unexpected preview size")
            l, m, r = np.hsplit((img[:, :, 0] > 150) & (img[:, :, 1] > 145), 3)
            if min(l.sum(), m.sum(), r.sum()) < 100:
                continue
            now = time.perf_counter()
            shift = center(r)-base
            frames.append((now, score(l, bind), score(m, fixed), shift,
                           score(r, np.roll(bind, round(shift[0]), axis=1))))
            if now-frames[0][0] > 3.5 and len(frames) >= 24:
                break
    finally:
        api("native_stop")
    require(len(frames) >= 24, "insufficient native frames with all three silhouettes")
    def metric(i):
        return dict(minIoU=round(min(f[i][0] for f in frames), 6),
                    maxCenterError=round(max(f[i][1] for f in frames), 4))
    dx = [f[3][0] for f in frames]
    return dict(frames=len(frames), bind=metric(1), edited=metric(2), alignedMotion=metric(4),
                motionRange=[round(float(min(dx)), 4), round(float(max(dx)), 4)],
                verticalDrift=round(float(max(abs(f[3][1]) for f in frames)), 4),
                intermediatePositions=len({round(x) for x in dx if abs(x)<34}))


def check(result):
    for name in ("bind", "edited", "alignedMotion"):
        require(result[name]["minIoU"] > .98 and result[name]["maxCenterError"] < 1.2,
                "unexpected native silhouette: "+name)
    require(np.max(np.abs(np.array(result["motionRange"])-[-36,36]))<1.2 and
            result["verticalDrift"]<1.2 and result["intermediatePositions"]>=5, "unexpected motion path")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source", "assets", "exe", "report"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--player", type=Path)
    parser.add_argument("--mode", choices=("cli", "mcp", "both"), default="both")
    args = parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    data = mesh(args.source.resolve())
    results = {}
    with tempfile.TemporaryDirectory() as folder:
        for mode in (("cli","mcp") if args.mode == "both" else (args.mode,)):
            with ExitStack() as stack:
                api = Session(stack, args.exe.resolve(), args.player.resolve() if args.player else None,
                              args.assets.resolve(), Path(folder)/mode, mode=="mcp")
                result = dict(sha256=prepare(api, args.assets.resolve(), data))
                if args.player:
                    result.update(live(api, data))
                print(mode, result, flush=True)
                results[mode]=result
                args.report.write_text(json.dumps(results, indent=2)+"\n", encoding="utf-8")
                if args.player:
                    check(result)
    require(len({r["sha256"] for r in results.values()})==1, "CLI/MCP exports differ")
