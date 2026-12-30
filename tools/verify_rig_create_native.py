# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check newly authored skinned grids, UV orientation and motion on an isolated native scene."""
import argparse
from collections import Counter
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

from verify_rig_native import WIDTH, HEIGHT, center, score, mask, Session, require, capture
from verify_rigs import geometry, motions, entries

COLORS = [[221, 49, 46], [47, 209, 84], [47, 105, 223], [238, 202, 59]]
RECIPE = dict(columns=4, rows=4, binding="smooth",
              bones=[dict(name="Anchor", x=-40,y=0), dict(name="Move",parent=0,x=40,y=0)],
              motions=[dict(name="Travel", fps=60, lastFrame=120),dict(name="Return", fps=24, lastFrame=4, mode="mirror")])


def reference():
    points = np.array([(x,y) for y in range(-60,61,30) for x in range(-80,81,40)], dtype=float)
    faces = []
    for row in range(4):
        for col in range(4):
            a = row*5+col
            faces.extend(((a,a+1,a+6),(a,a+6,a+5)))
    root = ((points-[-40,0])**2).sum(axis=1)
    tip = ((points-[40,0])**2).sum(axis=1)
    moved = points + (root/(root+tip))[:,None] * [24, 26]
    return points, moved, np.array(faces)


def steps(i):
    if i == 1:
        return []
    data = []
    for frame in range(121):
        if i == 2:
            data.append(dict(op="frame", clip=1,frame=frame,bone=1,x=104,y=26))
        else:
            x = np.interp(frame, [0,20,50,80,110,120], [-36,-36,36,36,-36,-36])
            data.append(dict(op="frame", clip=1,frame=frame,bone=0,x=float(x-40)))
    return data


def prepare(api, assets, replace=False):
    api("scene_new",title="Grid",width=WIDTH,height=HEIGHT,background="#000000",discard=True)
    image = np.array(COLORS, dtype=np.uint8).reshape(2,2,3).repeat(60,axis=0).repeat(80,axis=1)
    Image.fromarray(image).save(api.root/"blocks.png")
    for i in (1,2,3):
        obj = api("image_import", path="blocks.png", name=f"Grid {i}")
        require(obj["id"] == i, "unexpected layer ID")
        api("scene_set",id=i,path="/origin",value=f"{i*320-160} 210 0")
    for i in (1,2,3):
        before = api("rig_source",id=i)
        args = dict(id=i,recipe=RECIPE,expected=before["signature"])
        if i != 1:
            args["steps"] = steps(i)
        check = api("rig_create", **args, validateOnly=True)
        require(not check["changed"] and api("rig_source",id=i)==before,"preview modified source")
        result = api("rig_create", **args)
        require(result["sha256"]==check["sha256"] and result["newFiles"]==2,"creation output")
        api("scene_undo")
        require(api("rig_source",id=i)==before,"undo did not restore source")
        api("scene_redo")
        require(api("rig_get",id=i)["sha256"]==result["sha256"],"redo lost model")
    if replace:
        for i,(w,h) in enumerate([(80,60),(320,240),(160,120)],1):
            old = api("rig_get",id=i)
            tile = np.roll(np.array(COLORS,dtype=np.uint8),1,axis=0).reshape(2,2,3)
            Image.fromarray(tile.repeat(h//2,axis=0).repeat(w//2,axis=1)).save(api.root/"colour.png")
            info = api("media_replace",id=i,path="colour.png")
            require(info["preservedRig"] and [info["width"],info["height"]]==[w,h],"mesh replacement")
            require(api("scene_get",id=i)["value"]["size"]=="160 120","replacement changed mesh bounds")
            new = api("rig_get",id=i)
            require(all(old[k]==new[k] for k in ("instances","clips","bones","triangles","vertices")),
                    "lost motion or weights")
            api("scene_undo")
            require(api("rig_get",id=i)==old,"undo changed original")
            api("scene_redo")
            require(api("rig_get",id=i)==new,"redo mismatch")
    api("project_export",output="grid",preview=False)
    file = api.root/"grid/scene.pkg"
    api("scene_open",input="grid/project.json",discard=True)
    bundle = entries(file)
    require(b"script" not in bundle["scene.json"] and len(json.loads(bundle["scene.json"])["objects"])==3,
            "only isolated test images are allowed")
    refs = api("asset_check",root=str(assets))
    require(refs["rigCheck"]==dict(ready=True,instances=3,models=3,materials=3,textures=3)
            and not refs["issues"] and not refs["counts"]["blocked"] and not refs["counts"]["missing"],
            "unresolved native input")
    counts = Counter()
    points, moved, faces = reference()
    for i in (1,2,3):
        info = api("rig_get",id=i)
        data = bundle[info["file"]]
        require(data[:9]==b"MDLV0019\0" and info["sections"]==["MDLS0002","MDLA0005"],"unexpected layout")
        require(info["instances"][0]["animation"]==1 and info["clips"][1]["mode"]=="mirror","unexpected instances")
        desc = json.loads(bundle[info["image"]])
        require(desc["material"]==info["material"] and desc["puppet"]==info["file"],"bad descriptor")
        geometry(api,data,info,counts)
        motions(api,data,info,counts)
        start = data.index(0,21)+37
        require(struct.unpack_from("<I",data,start-4)[0]==80*25,"unexpected vertices")
        for n,(x,y) in enumerate(points):
            values = struct.unpack_from("<10f4I6f",data,start+n*80)
            require(np.allclose(values[:3],(x,y,0)) and np.allclose(values[-2:],(x/160+.5,.5-y/120)) and
                    abs(sum(values[14:18])-1)<1e-6 and max(values[10:14])<2,"UV or weights")
        for f in (0,35,65,120):
            page = api("rig_mesh",id=i,clip=1,frame=f)
            desired = (points,moved,points+[{0:-36,35:0,65:36,120:-36}[f],0])[i-1]
            require(np.max(np.abs([v["deformed"][:2] for v in page["vertices"]]-desired))<.001
                    and np.array_equal(page["triangles"],faces), "incorrect preview")
    require(counts["samples"]==756 and counts["weighted"]==75,"unexpected sample count")
    return sha256(file.read_bytes()).hexdigest()


def measure(api, replace=False):
    expected_colors = np.roll(COLORS,1,axis=0) if replace else COLORS
    points, moved, faces = reference()
    # mask() in the shared reference routine uses a fixed X offset of 374.
    bind = mask(points-[214,0],faces)
    tip = mask(moved-[214,0],faces)
    centers = np.array([[120,180],[200,180],[120,240],[200,240]])
    samples = []
    try:
        api("native_start",width=WIDTH,height=HEIGHT)
        end = time.perf_counter()+12
        while time.perf_counter()<end:
            img = np.asarray(capture(api).convert("RGB"))
            require(img.shape==(HEIGHT,WIDTH,3),"preview dimensions")
            left, mid, right = np.hsplit(img.max(axis=2)>128,3)
            if min(left.sum(),mid.sum(),right.sum()) < 100:
                continue
            delta = center(right)-center(bind)
            color = np.abs(img[centers[:,1],centers[:,0]].astype(float)-expected_colors).max()
            samples.append((time.perf_counter(),score(left,bind),score(mid,tip),
                            score(right,np.roll(bind,round(delta[0]),axis=1)),delta,float(color)))
            if samples[-1][0]-samples[0][0]>=3.5 and len(samples)>=30:
                break
    finally:
        api("native_stop")
    require(len(samples)>=30,"not enough frames with three visible meshes")
    delta = np.array([f[4] for f in samples])
    return dict(frames=len(samples), minIoU=[round(min(f[i][0] for f in samples),6) for i in (1,2,3)],
                maxCenterError=[round(max(f[i][1] for f in samples),5) for i in (1,2,3)],
                dx=[float(delta[:,0].min()),float(delta[:,0].max())],
                verticalDrift=float(abs(delta[:,1]).max()),maxChannelError=max(f[5] for f in samples),
                intermediate=len({round(d) for d in delta[:,0] if abs(d)<34}))


def validate_measurement(result):
    require(min(result["minIoU"])>.985 and max(result["maxCenterError"])<1.2 and
            result["maxChannelError"]<=3 and result["intermediate"]>=5 and
            result["verticalDrift"]<=1 and np.allclose(result["dx"],[-36,36],atol=1.2),
            "native rendering differs from expected colour, coverage or movement")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe","assets","report"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--player",type=Path)
    parser.add_argument("--mode",choices=["cli","mcp","both"],default="both")
    parser.add_argument("--replace", action="store_true")
    args = parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    results = {}
    with tempfile.TemporaryDirectory() as folder:
        for mode in (["cli","mcp"] if args.mode=="both" else [args.mode]):
            with ExitStack() as stack:
                api = Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                              args.assets.resolve(),Path(folder)/mode,mode=="mcp")
                result = dict(sha256=prepare(api,args.assets.resolve(),args.replace))
                if args.player:
                    result.update(measure(api,args.replace))
                results[mode] = result
                print(mode,result,flush=True)
                args.report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")
                if args.player:
                    validate_measurement(result)
    require(len({r["sha256"] for r in results.values()})==1,"inconsistent exports")
