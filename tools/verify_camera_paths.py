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
from verify_component_pixels import capture, ready
from verify_interaction import aligned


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
    if scenario in ("motion","loop"):
        zooms=[v[2] for v in values]
        result.update(zoomMin=min(zooms),zoomMax=max(zooms),
                      moving=len(set(round(z,2) for z in zooms if 1.01<z<1.49)),
                      maxCenterError=max(max(abs(x+24-96*(z-1)),abs(y+16-64*(z-1))) for x,y,z,_ in values))
        if scenario=="loop":
            plateaus=[]
            for z in zooms:
                if z<=1.01 or z>=1.49:
                    flag=round(2*z)-2
                    if not plateaus or plateaus[-1]!=flag:
                        plateaus.append(flag)
            result["plateaus"]=plateaus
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
    if scenario in ("motion","loop"):
        require(result["moving"]>=6 and result["zoomMin"]<=1.01 and result["zoomMax"]>=1.49,
                "expected both plateaus and intermediate positions")
        require(result["maxCenterError"]<1.5,"motion mismatch")
        if scenario=="loop":
            require(result["plateaus"][:5]==[0,1,0,1,0],"loop did not repeat or entered next clip")
    elif scenario=="queue":
        visits=result["visits"]
        require(len(visits)>=3 and all(x==(-20 if i%2==0 else 20) for i,x in enumerate(visits)),
                "unexpected path order or hidden clip")
    else:
        require(result["maxError"]<1,"unexpected pose")


def authored(api,scenario):
    # Use the product's document API throughout, including the initial camera.
    # The control fixture below writes a separate manifest by hand.
    steps=[dict(op="queue",queue="sequential")]
    def start(name,length,**options):
        steps.append(dict(op="create",name=name,length=length,**options))

    def set_key(idx,frame,x,y,z):
        steps.append(dict(op="key",index=idx,frame=frame,x=x,y=y,zoom=z))

    if scenario=="queue":
        for i,x in enumerate((-20,0,20)):
            start("Station "+str(i+1),45,visible=i!=1)
            for f in (0,45):
                set_key(i,f,x,0,1)
    elif scenario=="fixed":
        start("Marker view",120)
        for f in (0,120):
            set_key(0,f,32,16,1.5)
    else:
        length=60 if scenario=="loop" else 120
        start("Marker view",length,mode="loop" if scenario=="loop" else "single")
        for f in (0,length//4):
            set_key(0,f,-24,-16,1)
        for f in (3*length//4,length):
            set_key(0,f,24,16,1.5)
        if scenario=="loop":
            # A distinct second clip makes a return to the first unambiguous.
            start("Exit",60)
            for f in (0,60):
                set_key(1,f,0,70,1)
    before=api("camera_path_get")
    require(before["editable"] and before["create"] and before["count"]==0,"new camera draft")
    checked=api("camera_path_edit",steps=steps,expected=before["expected"],validateOnly=True)
    require(api("camera_path_get")==before,"validation modified scene")
    created=api("camera_path_edit",steps=steps,expected=before["expected"])
    require(created["id"]==3 and created["source"]=="package" and created["changed"] and
            created["document"]==checked["document"],"wrong camera data")
    if scenario in ("motion","loop"):
        for f in (0,length/4,length*3/8,length/2,length*3/4,length):
            v=api("camera_path_sample",id=3,index=0,frame=f)
            t=max(0,min(1,(f/length-.25)*2))
            require(max(abs(v["x"]-(-24+48*t)),abs(v["y"]-(-16+32*t)),abs(v["zoom"]-(1+t/2)))<1e-6,
                    "authored motion sample")
    current=api("camera_path_get",id=3)
    api("scene_undo")
    require(api("camera_path_get")==before,"camera undo")
    api("scene_redo")
    require(current==api("camera_path_get",id=3),"camera redo")
    api("project_export",output="loose",format="loose",preview=False)
    folder=api.root/"loose"
    manifest=json.loads((folder/"wpe-package.json").read_bytes())["entries"]
    require(current["path"] in manifest and
            json.loads((folder/current["path"]).read_bytes())==current["document"],"unindexed paths")
    require(isinstance(json.loads((folder/"project.json").read_bytes())["general"]["properties"],dict),
            "no native property container")
    api("scene_open",input="loose",discard=True)
    require(current==api("camera_path_get",id=3),"loose paths")
    return current["layer"],current["document"]


def reference(api,scenario):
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
    return layer,path


def build(api,scenario,author):
    api("scene_new",title="Orthographic markers",width=640,height=360,background="#000000",discard=True)
    for color,x in [("#ff0000",240),("#00ff00",400)]:
        item=api("solid_create",width=24,height=24,color=color)
        api("canvas_transform",id=item["id"],x=x,y=180)
    layer,path=authored(api,scenario) if author else reference(api,scenario)
    require(api("scene_projection")["cameras"][0]["paths"]==len(path["paths"]),"unreadable curve path")
    api("project_export",output="packed",format="packed",preview=False)
    api("scene_open",input="packed/project.json",discard=True)
    require(api("scene_get",id=3)["value"]==layer and
            api("scene_projection")["cameras"][0]["paths"]==len(path["paths"]),"path reference changed")
    if author:
        require(api("camera_path_get",id=3)["document"]==path,"packed values")
    return sha256((api.root/"packed/scene.pkg").read_bytes()).hexdigest()


def live_edit(api):
    """Check both the committed path and the two history positions on real frames."""
    result={}
    for action in ("edit","undo","redo"):
        if action=="edit":
            steps=[dict(op="key",index=0,frame=f,x=0,y=0,zoom=1) for f in (0,120)]
            require(api("camera_path_edit",id=3,steps=steps)["changed"],"no camera edit")
        else:
            api("scene_"+action)
            if api("native_status")["stale"]:
                api("native_refresh")
        pair=measure(ready(api))
        require(api("native_status")["viewport"]["mode"]=="edit","lost edit mode")
        expected=([[152,204,36,36],[392,204,36,36]] if action=="undo"
                  else [[240,180,24,24],[400,180,24,24]])
        require(pair==expected,f"wrong {action} projection {pair}")
        result[action]=pair
    return result


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    player=args.player.resolve(strict=True) if args.player else None
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        api=Session(stack,args.exe.resolve(),player,args.assets.resolve(),Path(tmp)/"chart",args.mcp)
        result=dict(package=build(api,args.scenario,args.author),scenario=args.scenario,
                    authored=args.author,interface="mcp" if args.mcp else "cli")
        print("Packed and reopened marker fixture",flush=True)
        if not player:
            return result
        frames=[]
        try:
            interactive=args.author and args.scenario=="fixed"
            api("native_start",width=640,height=360,interactive=interactive)
            if interactive:
                aligned(api,1)
                api("native_mode",mode="edit")
            start=monotonic()
            while monotonic()-start<7:
                if (args.scenario=="fixed" and len(frames)>=12) or (len(frames)>12 and monotonic()-start>=5.2):
                    break
                m=measure(capture(api))
                if len(m)==2:
                    frames.append(m)
                sleep(.035)
            if interactive:
                result["live"]=live_edit(api)
                print("Live camera edits",result["live"],flush=True)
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
    parser.add_argument("--scenario",choices=("fixed","motion","queue","loop"),default="fixed")
    parser.add_argument("--author",action="store_true")
    parser.add_argument("--mcp",action="store_true")
    args=parser.parse_args()
    require(args.scenario!="loop" or args.author,"loop test needs --author")
    report=args.report.resolve()
    require(not report.exists() and report.suffix==".json" and not args.report.is_symlink()
            and not report.is_relative_to(args.assets.resolve().parent),"use a fresh separate report")
    result=run(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    if args.player:
        check(result["summary"],args.scenario)
