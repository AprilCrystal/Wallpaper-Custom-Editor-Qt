# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check local bone rotations, anisotropic scales and ordered native playback blends."""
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

from verify_rig_native import (WIDTH, HEIGHT, reference, mask, score, mesh, source_project,
                               entries, capture, Session, require)

ROTATIONS = (13, -24)
SCALES = ((1.07, .94), (.88, 1.09))


def expected(data):
    points, _, faces = reference(data)
    start = data.index(0, 21)+37
    weights = np.zeros((len(points), 2))
    for i in range(len(points)):
        values = struct.unpack_from("<4I4f", data, start+80*i+40)
        for b, w in zip(values[:4], values[4:]):
            weights[i, b] += w
    origins = np.array([[-147.7264404296875, 84.999267578125], [-100.712158203125, -120.85455322265625]])
    require(np.allclose(weights.sum(axis=1), 1), "unexpected binding")
    rotations = []
    for degrees, scale in zip(ROTATIONS, SCALES):
        a = np.deg2rad(degrees)
        c, s = np.cos(a), np.sin(a)
        rotations.append(np.array([[c,-s],[s,c]]) @ np.diag(scale))
    root = (points-origins[0]) @ rotations[0].T + origins[0]
    child = ((points-origins.sum(axis=0)) @ rotations[1].T + origins[1]) @ rotations[0].T + origins[0]
    rotated = weights[:,:1]*root + weights[:,1:]*child
    # An absolute 50% mix followed by a 25% additive instance on the
    # same translated sample should accumulate to 75% of that translation.
    return origins, faces, (points, rotated, points+[30,-15])


def prepare(api, assets, data):
    source_project(api, data)
    origins, faces, shapes = expected(data)
    for layer in (2, 3):
        state = api("rig_get", id=layer)
        require(state["sha256"] == sha256(data).hexdigest() and not state["instances"], "unreviewed model")
        edits = [dict(op="attach", clip=1165)]
        for f in range(121):
            for b, (x,y) in enumerate(origins):
                if layer == 3 and b == 0:
                    x += 40
                    y -= 20
                scale = SCALES[b] if layer == 2 else (1, 1)
                edits.append(dict(op="frame", clip=1165, frame=f, bone=b, x=float(x), y=float(y),
                                  angle=ROTATIONS[b] if layer == 2 else 0, scaleX=scale[0], scaleY=scale[1]))
        if layer == 3:
            edits.append(dict(op="attach", clip=1165, name="Overlay"))
            p, q = api("rig_get", id=3, steps=edits)["instances"]
            edits.extend([dict(op="play", instance=p["id"], blend=.5),
                          dict(op="play", instance=q["id"], additive=True, blend=.25)])
        api("rig_edit", id=layer, steps=edits, expected=state["signature"])
    api("project_export", output="turn", preview=False)
    file = api.root/"turn/scene.pkg"
    api("scene_open", input="turn/project.json", discard=True)
    report = api("asset_check", root=str(assets))
    require(not report["issues"] and not report["counts"]["missing"] and not report["counts"]["blocked"],
            "resource dependencies")
    require(api("rig_get", id=1)["sha256"] == sha256(data).hexdigest(), "rest changed")
    require(b"script" not in entries(file)["scene.json"], "unexpected runtime scripts")
    posed = api("rig_mesh", id=2, clip=1165, frame=17)
    points = np.array([p["deformed"][:2] for p in posed["vertices"]])
    require(np.max(np.abs(points-shapes[1])) < .001, "rotation or scale mismatch before playback")
    return sha256(file.read_bytes()).hexdigest(), [mask(p, faces) for p in shapes]


def measure(api, refs):
    samples = []
    try:
        api("native_start", width=WIDTH, height=HEIGHT)
        due = time.perf_counter()+12
        while time.perf_counter() < due and len(samples)<24:
            img = np.asarray(capture(api).convert("RGB"))
            require(img.shape == (HEIGHT, WIDTH, 3), "preview size")
            patches = np.hsplit((img[:,:,0]>150) & (img[:,:,1]>145),3)
            if min(p.sum() for p in patches) < 100:
                continue
            samples.append([score(p, r) for p, r in zip(patches, refs)])
    finally:
        api("native_stop")
    require(len(samples)==24, "incomplete capture")
    return dict(frames=len(samples), minIoU=np.min(samples, axis=0)[:,0].round(6).tolist(),
                maxCenterError=np.max(samples, axis=0)[:,1].round(4).tolist())


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","source","report"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--player", type=Path)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    data=mesh(args.source.resolve())
    results={}
    with tempfile.TemporaryDirectory() as folder:
        for mode in ("cli","mcp"):
            with ExitStack() as stack:
                api=Session(stack, args.exe.resolve(), args.player.resolve() if args.player else None,
                            args.assets.resolve(), Path(folder)/mode, mode=="mcp")
                digest, refs=prepare(api, args.assets.resolve(), data)
                result=dict(sha256=digest)
                if args.player:
                    result.update(measure(api,refs))
                results[mode]=result
                print(mode,result,flush=True)
                args.report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")
                if args.player:
                    require(min(result["minIoU"])>.98 and max(result["maxCenterError"])<1.2,
                            "native joint transforms or ordered blend differ from reference")
    require(results["cli"]["sha256"]==results["mcp"]["sha256"],"export mismatch")
