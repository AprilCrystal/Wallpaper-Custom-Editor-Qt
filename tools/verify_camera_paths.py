# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Identify the orthographic camera path transform on two generated solid markers."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile
from time import monotonic,sleep

from verify_live import Session,require
from verify_projection import measure
from verify_component_pixels import capture


def points(start,end):
    return [dict(frame=frame,value=value,front=dict(x=1,y=0,enabled=False),
                 back=dict(x=-1,y=0,enabled=False),lockangle=True,locklength=True)
            for frame,value in [(0,start),(120,end)]]


def vector(a,b):
    return {"c"+str(i):points(x,y) for i,(x,y) in enumerate(zip(a,b))}


def clip():
    return dict(id=1,name="Marker view",visible=True,
                options=dict(fps=30,length=120,mode="single",cameramode="fly",wraploop=False),
                eye=vector((32,16,500),(32,16,500)),center=vector((32,16,0),(32,16,0)),
                up=vector((0,1,0),(0,1,0)),zoom=points(1.5,1.5),fov=points(50,50))


def test_case(name):
    if name=="fixed":
        return [clip()]
    if name=="queue":
        first,hidden,last=clip(),clip(),clip()
        for index,item in enumerate((first,hidden,last),1):
            item.update(id=index,name="Station "+str(index),visible=index!=2)
            item["options"]["length"]=45
            eye=(20*(index-2),0,500)
            center=(*eye[:2],0)
            item.update(eye=vector(eye,eye),center=vector(center,center),zoom=points(1,1))
            for channel in channels(item):
                channel[-1]["frame"]=45
        return [first,hidden,last]
    item=clip()
    item.update(eye=vector((-24,-16,500),(24,16,500)),
                center=vector((-24,-16,0),(24,16,0)),zoom=points(1,1.5))
    for channel in channels(item):
        channel[1:1]=[dict(channel[0],frame=30),dict(channel[-1],frame=90)]
    return [item]


def channels(item):
    for name in ("eye","center","up"):
        yield from item[name].values()
    for name in ("fov","zoom"):
        yield item[name]


def measurement(pair):
    red,green=pair
    zoom=(green[0]-red[0])/160
    require(.1<zoom<4,"marker separation")
    x=(320-(red[0]+green[0])/2)/zoom
    y=((red[1]+green[1])/2-180)/zoom
    size=max(abs(n-24*zoom) for marker in pair for n in marker[2:])
    return x,y,zoom,size


def review(frames,scenario):
    require(len(frames)>=12,"not enough marker pairs")
    values=[measurement(f) for f in frames]
    result=dict(observations=len(values),maxSizeError=max(v[3] for v in values))
    if scenario=="motion":
        zooms=[v[2] for v in values]
        result.update(zoomMin=min(zooms),zoomMax=max(zooms),
                      moving=len(set(round(z,2) for z in zooms if 1.01<z<1.49)),
                      maxCenterError=max(max(abs(x+24-96*(z-1)),abs(y+16-64*(z-1))) for x,y,z,_ in values))
    elif scenario=="queue":
        visits=[]
        for x,y,z,_ in values:
            marker=round(x)
            if not visits or visits[-1]!=marker:
                visits.append(marker)
        result["visits"]=visits
    else:
        result["maxError"]=max(max(abs(x-32),abs(y-16),abs(z-1.5)*100) for x,y,z,_ in values)
    return result


def check(result,scenario):
    require(result["maxSizeError"]<=2,"unexpected marker size")
    if scenario=="motion":
        require(result["moving"]>=6 and result["zoomMin"]<=1.01 and result["zoomMax"]>=1.49,
                "expected both plateaus and intermediate positions")
        require(result["maxCenterError"]<1.5,"motion mismatch")
    elif scenario=="queue":
        require(result["visits"][:3]==[-20,20,-20],"unexpected path order")
    else:
        require(result["maxError"]<1,"unexpected pose")


def build(api,scenario):
    api("scene_new",title="Orthographic markers",width=640,height=360,background="#000000",discard=True)
    for color,x in [("#ff0000",240),("#00ff00",400)]:
        item=api("solid_create",width=24,height=24,color=color)
        api("canvas_transform",id=item["id"],x=x,y=180)
    camera=api("camera_edit",x=0,y=0,zoom=1)
    require(camera["created"] and camera["id"]==3,"wrong camera")
    api("project_export",output="loose",format="loose",preview=False)
    folder=api.root/"loose"
    require(isinstance(json.loads((folder/"project.json").read_bytes())["general"]["properties"],dict),
            "no native property container")
    raw=json.loads((folder/"scene.json").read_bytes())
    layer=raw["objects"][2]
    require(layer["id"]==3 and layer["camera"]=="default","wrong camera layer")
    layer.update(path="scripts/camera_paths_3.json",queuemode="sequential")
    (folder/"scripts").mkdir(exist_ok=True)
    path=dict(paths=test_case(scenario))
    (folder/layer["path"]).write_text(json.dumps(path),encoding="utf-8")
    descriptor=folder/"wpe-package.json"
    manifest=json.loads(descriptor.read_bytes())
    manifest["entries"].append(layer["path"])
    descriptor.write_text(json.dumps(manifest),encoding="utf-8")
    (folder/"scene.json").write_text(json.dumps(raw),encoding="utf-8")
    api("scene_open",input="loose",discard=True)
    require(api("scene_projection")["cameras"][0]["paths"]==len(path["paths"]),"unreadable curve path")
    api("project_export",output="packed",format="packed",preview=False)
    api("scene_open",input="packed/project.json",discard=True)
    require(api("scene_get",id=3)["value"]==layer and
            api("scene_projection")["cameras"][0]["paths"]==len(path["paths"]),"path reference changed")
    return sha256((api.root/"packed/scene.pkg").read_bytes()).hexdigest()


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    player=args.player.resolve(strict=True) if args.player else None
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        api=Session(stack,args.exe.resolve(),player,args.assets.resolve(),Path(tmp)/"chart",False)
        result=dict(package=build(api,args.scenario))
        print("Packed and reopened marker fixture",flush=True)
        if not player:
            return result
        frames=[]
        try:
            api("native_start",width=640,height=360)
            start=monotonic()
            while monotonic()-start<7:
                if (args.scenario=="fixed" and len(frames)>=12) or (len(frames)>12 and monotonic()-start>=5.2):
                    break
                m=measure(capture(api))
                if len(m)==2:
                    frames.append(m)
                sleep(.035)
        finally:
            api("native_stop")
        result["summary"]=review(frames,args.scenario)
        print(result["summary"],flush=True)
        result["frames"]=frames
        print("First and last red/green markers",frames[0],frames[-1],flush=True)
        return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","player","report"):
        parser.add_argument("--"+key,type=Path,required=key!="player")
    parser.add_argument("--scenario",choices=("fixed","motion","queue"),default="fixed")
    args=parser.parse_args()
    report=args.report.resolve()
    require(not report.exists() and report.suffix==".json" and not args.report.is_symlink()
            and not report.is_relative_to(args.assets.resolve().parent),"use a fresh separate report")
    result=run(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    if args.player:
        check(result["summary"],args.scenario)
