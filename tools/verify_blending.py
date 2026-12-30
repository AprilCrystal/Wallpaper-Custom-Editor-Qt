# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Controlled palette for static and native layer blend comparisons."""
import argparse
import ctypes
import os
from contextlib import ExitStack
from hashlib import sha256
import json
from pathlib import Path
import tempfile

from PIL import Image
from verify_component_pixels import capture
from verify_live import Session, read_scene, require

BASE = [(45, 130, 216), (140, 48, 116), (10, 18, 28), (123, 170, 194),
        (199, 190, 52), (0, 255, 90), (244, 230, 211), (68, 90, 164),
        (255, 255, 255), (0, 0, 0), (14, 40, 188), (130, 164, 105)]
SOURCE = [(96, 180, 214), (187, 113, 23), (29, 50, 74), (211, 201, 192),
          (62, 71, 140), (255, 0, 166), (110, 120, 130), (0, 51, 255),
          (220, 83, 166), (11, 125, 215), (128, 128, 128), (158, 225, 38)]
ALPHAS = (255, 128, 61, 0)
STEP = 16
WIDTH = len(BASE) * len(ALPHAS) * STEP
HEIGHT = (33+1)*STEP


def palette(root):
    background = Image.new("RGB", (WIDTH, HEIGHT))
    layer = Image.new("RGBA", (WIDTH, STEP))
    for col in range(WIDTH//STEP):
        x = col * STEP
        i = col % len(BASE)
        alpha = ALPHAS[col//len(BASE)]
        background.paste(BASE[i], (x, 0, x+STEP, HEIGHT))
        layer.paste((*SOURCE[i], alpha), (x, 0, x+STEP, STEP))
    background.save(root/"base.png")
    layer.save(root/"swatches.png")


def centers(image, top):
    pixels = image.convert("RGB").load()
    return [list(pixels[x*STEP + STEP//2, top*STEP + STEP//2]) for x in range(WIDTH//STEP)]


def prepare(api, assets, opacity):
    name = f"palette-{round(opacity*100)}"
    api("scene_new", title="Blend check", width=WIDTH, height=HEIGHT, background="#000000", discard=True)
    api("image_import", path="base.png")
    for mode in range(33):
        item = api("image_import", path="swatches.png")["id"]
        api("canvas_transform", id=item, x=WIDTH/2, y=HEIGHT-(mode+1.5)*STEP)
        if opacity!=1:
            api("canvas_opacity", id=item, opacity=opacity)
        state = api("canvas_blend", id=item, mode=mode)
        require(state["blendMode"] == mode and state["ignoresOpacity"] == (mode in (5, 10)),
                "mode not applied")
        if mode:
            api("scene_undo")
            require(api("canvas_state", id=item)["blendMode"] == 0, "undo changed another field")
            api("scene_redo")
            require(api("canvas_state", id=item)["blendMode"] == mode, "redo changed another field")
    api("project_export", output=name, preview=False, format="packed")
    pkg = api.root/name/"scene.pkg"
    doc = read_scene(pkg)[0]
    require(len(doc["objects"]) == 34 and
            [v.get("colorBlendMode", 0) for v in doc["objects"][1:]] == list(range(33)), "wrong layer modes")
    api("scene_open", input=name+"/project.json", discard=True)
    checks = api("asset_check",root=str(assets))["counts"]
    require(not checks["blocked"] and not checks["missing"], "asset failure")
    check = api("scene_preview", output=name+".png", maxEdge=WIDTH, root=str(assets))
    require(check["drawn"] == (3 if opacity == 0 else 34) and
            check["hidden"] + check["drawn"] == 34 and not check["issues"] and not check["failed"], "incomplete static palette")
    with Image.open(api.root/(name+".png")) as image:
        rows = [centers(image,i+1) for i in range(33)]
    return dict(rows=rows, package=sha256(pkg.read_bytes()).hexdigest(), issues=check["issues"])


def native(api, frames):
    ready = []
    try:
        api("native_start", width=WIDTH, height=HEIGHT)
        for _ in range(frames+20):
            im = capture(api)
            require(im.size == (WIDTH, HEIGHT), "unexpected WGC size")
            if any(abs(i-j)>1 for x,y in zip(centers(im,0),BASE*len(ALPHAS)) for i,j in zip(x,y)):
                ready.clear()
                continue
            data = [centers(im,i) for i in range(34)]
            if ready and data != ready[-1]:
                ready.clear()
            ready.append(data)
            if len(ready)>=frames:
                break
    finally:
        api("native_stop")
    require(len(ready)==frames and all(row==ready[-1] for row in ready), "unstable native test chart")
    return ready[-1]


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    report = []
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        root=Path(folder)
        for flag in [False, True]:
            key = "mcp" if flag else "cli"
            api = Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                          args.assets.resolve(),root/key,flag)
            palette(api.root)
            for opacity in [1.0, .47, 0., .01]:
                data = prepare(api,args.assets.resolve(),opacity)
                row = dict(via=key, opacity=opacity, data=data)
                if args.player:
                    observed=native(api,args.frames)
                    row["background"] = observed[0]
                    row["native"] = observed[1:]
                    row["frames"] = args.frames
                    row["maxByMode"] = [max(abs(p-q) for a,b in zip(x,y) for p,q in zip(a,b))
                                      for x,y in zip(data["rows"],row["native"])]
                    print(key, opacity, row["maxByMode"], flush=True)
                report.append(row)
    for a,b in zip(report[:4],report[4:]):
        require(a["opacity"]==b["opacity"] and a["data"]==b["data"],"CLI/MCP package or pixel mismatch")
        if args.player:
            require(a["native"]==b["native"],"CLI/MCP native palette mismatch")
    return report


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for opt in ["exe","assets","report"]:
        parser.add_argument("--"+opt,required=True,type=Path)
    parser.add_argument("--player",type=Path)
    parser.add_argument("--frames",type=int,choices=range(1,61),default=6)
    args=parser.parse_args()
    rows=run(args)
    args.report.write_text(json.dumps(rows,separators=(",",":"))+"\n",encoding="utf-8")
    if args.player:
        require(all(max(row["maxByMode"])<=2 for row in rows), "palette drift exceeded 2 channel levels")
