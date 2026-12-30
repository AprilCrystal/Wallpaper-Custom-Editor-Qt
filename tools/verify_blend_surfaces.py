# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Measure untextured surfaces, glyph interiors, edges and visibility in isolated native charts."""
import argparse
import ctypes
import os
from contextlib import ExitStack
from hashlib import sha256
import json
from pathlib import Path
import tempfile

import numpy as np
from PIL import Image
from verify_component_pixels import capture
from verify_live import Session, require

W,H=960,768
bg=(69,130,216)

def board(api,kind,opacity,assets):
    api("scene_new",title=kind,width=W,height=H,background="#4582d8",discard=True)
    for i,mode in enumerate(list(range(33))+[5,10]):
        args=dict(width=90,height=80) if kind=="solid" else dict(text="H",pointSize=20,root=str(assets),paddingX=0,paddingY=0)
        layer=api(kind+"_create",color="#bf6240",opacity=opacity,**args)["id"]
        api("canvas_transform",id=layer,x=i%6*160+80,y=H-(i//6*128+64))
        changed=api("canvas_blend",id=layer,mode=mode)
        require(changed["ignoresOpacity"]==(kind=="solid" and mode in (5,10)),"opacity metadata")
        if i>32: api("canvas_visible",id=layer,visible=False)
    name=kind+str(round(opacity*100))
    api("project_export",output=name,format="packed",preview=False)
    api("scene_open",input=name+"/project.json",discard=True)
    check=api("asset_check",root=str(assets))["counts"]
    require(not check["blocked"] and not check["missing"],"missing")
    p=api("scene_preview",output=name+".png",maxEdge=W,root=str(assets))
    require(not p["failed"],"preview failed")
    require(p["hidden"]==(2 if opacity else 33 if kind=="solid" else 35),"hidden layer count")
    return name


def tiles(im):
    # Exclude the outer window corners. Native and Qt rasterizers can
    # position glyphs differently, so calibrate their interior masks separately.
    pixels=np.array(im.convert("RGB"), dtype=np.int16)
    return pixels.reshape(6,128,6,160,3).transpose(0,2,1,3,4).reshape(36,128,160,3)[:,8:-8,8:-8]


def interior(board):
    normal=board[0]
    ink=np.max(abs(normal-[191,98,64]),axis=2)<=1
    safe=ink.copy()
    for delta in (-1,1,-2,2):
        safe &= np.roll(ink,delta,0)&np.roll(ink,delta,1)
    require(safe.sum()>=32,"no interior for calibration")
    return safe


def measures(board,mask):
    covered=np.max(abs(board-bg),axis=3)>3
    count=covered.sum(axis=(1,2))
    require(not np.any(count[33:]),"hidden min or max layer drew pixels")
    centers=np.median(board[:33,mask,:],axis=1)
    return dict(calibration=int(mask.sum()),rgb=centers.tolist(),area=count.tolist())


def render(api):
    previous=None
    frames=0
    try:
        api("native_start",width=W,height=H)
        for _ in range(30):
            im=capture(api).convert("RGB")
            require(im.size==(W,H),"dimensions")
            if max(abs(a-b) for a,b in zip(im.getpixel((W-80,H-64)),bg))>1:
                frames=0
                continue
            current=im.tobytes()
            frames=frames+1 if current==previous else 1
            previous=current
            if frames==6: return im
    finally:
        api("native_stop")
    raise ValueError("not stable")

def check_surface(api,assets,kind,opacity,masks):
    name=board(api,kind,opacity,assets)
    with Image.open(api.root/(name+".png")) as im:
        static=tiles(im)
    native=tiles(render(api))
    if opacity==1:
        masks["static"]=interior(static)
        masks["native"]=interior(native)
    a=measures(static,masks["static"])
    b=measures(native,masks["native"])
    errors=abs(np.array(a["rgb"])-np.array(b["rgb"])).max(axis=1)
    if opacity==0:
        for values in (a,b):
            visible=[i for i,n in enumerate(values["area"]) if n]
            require(visible==([5,10] if kind=="solid" else []),"opacity zero behavior")
    if kind=="text" and opacity:
        for values in (a,b):
            for i in (5,10):
                require(values["area"][i]<=values["area"][0]*1.5,"text bounding box flood")
    geometry={}
    if opacity==1:
        def binary(chart):
            return np.max(abs(chart[0]-bg),axis=2)>3
        x,y=binary(static),binary(native)
        geometry=dict(iou=float((x&y).sum()/(x|y).sum()),
                      centerError=float(np.linalg.norm(np.argwhere(x).mean(0)-np.argwhere(y).mean(0))))
    package=(api.root/name/"scene.pkg").read_bytes()
    return dict(name=name,static=a,native=b,errors=errors.tolist(),normal=geometry,frames=6,
                package=sha256(package).hexdigest(),nativeInterior=sha256(native.tobytes()).hexdigest())


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    result=[]
    with tempfile.TemporaryDirectory() as folder,ExitStack() as stack:
        for flag in [False,True]:
            api=Session(stack,args.exe.resolve(),args.player.resolve(),args.assets.resolve(),Path(folder)/str(flag),flag)
            for kind in ("solid","text"):
                masks={}
                for opacity in (1.,.47,0.):
                    row=check_surface(api,args.assets.resolve(),kind,opacity,masks)
                    print(flag,row["name"],max(row["errors"]),row["normal"],flush=True)
                    result.append(row)
    require(result[:6]==result[6:],"CLI/MCP native, static or package discrepancy")
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","player","report"):
        parser.add_argument("--"+key,required=True,type=Path)
    args=parser.parse_args()
    rows=run(args)
    args.report.write_text(json.dumps(rows,separators=(",",":"))+"\n",encoding="utf-8")
    require(all(max(row["errors"])<=2 for row in rows),"interior discrepancy > 2")
