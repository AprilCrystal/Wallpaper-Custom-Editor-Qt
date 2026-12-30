"""Serial, opt-in native position and camera checks using isolated solid markers."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
from contextlib import ExitStack
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile
import time
from PIL import Image
from verify_canvas import Pair
from collections import Counter

from verify_live import Session, require, read_scene
from verify_component_pixels import capture


def fixture(api, script, zoom, camera_x):
    api("scene_new", title="Projection test", width=640, height=360, background="#000000", discard=True)
    folder = "marker-" + str(zoom) + "-" + str(camera_x)
    api("project_export", output=folder, format="loose", preview=False)
    target = api.root / folder
    scene = json.loads((target/"scene.json").read_bytes())
    project = json.loads((target/"project.json").read_bytes())
    properties = project["general"]["properties"]

    def coordinates(key, x, y):
        pair = {}
        for k, v in (("x", x), ("y", y)):
            name = key + k
            properties[name] = dict(type="slider", value=v, min=-1, max=1, text=name,
                                    order=len(properties), fraction=True, precision=4, step=0.001)
            pair[k] = dict(user=name, value=0.5)
        return dict(value="0 0 0", script=script, scriptproperties=pair)

    # Reconstruct no workshop content. Only the reviewed position script from
    # the specified sample is used on two synthetic markers and a parent.
    common = dict(image="models/util/solidlayer.json", size="24 24", solid=True, visible=True)
    scene["objects"] = [
        dict(id=1, name="parent", origin=coordinates("group",.5,.5), scale="0.5 0.5 1"),
        dict(id=2, name="child", parent=1, color="1 0 0", origin=coordinates("child",-.25,.25), **common),
        dict(id=3, name="root", color="0 1 0", origin=coordinates("main",.625,.375), **common),
    ]
    if zoom>0:
        scene["objects"].append(dict(id=4, name="Camera", origin=f"{camera_x} 0 500",
                                     camera="default", zoom=zoom, fov=50, solid=True, queuemode="random",
                                     path="scripts/camera_paths_4.json"))
        (target/"scripts").mkdir(exist_ok=True)
        (target/"scripts/camera_paths_4.json").write_text('{"paths":[]}', encoding="utf-8")
        descriptor=target/"wpe-package.json"
        manifest=json.loads(descriptor.read_bytes())
        manifest["entries"].append("scripts/camera_paths_4.json")
        descriptor.write_text(json.dumps(manifest),encoding="utf-8")
    for name, data in (("project",project),("scene",scene)):
        (target/(name+".json")).write_text(json.dumps(data,ensure_ascii=False),encoding="utf-8")
    api("scene_open",input=folder,discard=True)
    if zoom>0:
        require(api("scene_projection")["cameras"][0]["pathState"]=="empty","path missing from package")
    if zoom<0:
        api("camera_edit",zoom=-zoom,x=camera_x,y=-16)


def measure(image):
    out = []
    for ch in ("R","G"):
        box = image.getchannel(ch).point(lambda x: 255 if x>150 else 0).getbbox()
        if box:
            l,t,r,b=box
            out.append([round((l+r)*320/image.width,3),round((t+b)*180/image.height,3),
                        round((r-l)*640/image.width,3),round((b-t)*360/image.height,3)])
    return out


def play(api):
    try:
        api("native_start",width=640,height=360)
        previous = None
        deadline = time.monotonic()+12
        while time.monotonic()<deadline:
            frame = capture(api)
            values = measure(frame)
            if len(values)==2 and previous==values:
                return values
            previous = values
            time.sleep(.15)
        raise ValueError(f"No stable red/green markers. Last values {previous}")
    finally:
        api("native_stop")


def offline(args,work,stack):
    api=Pair(stack,args.exe.resolve(strict=True),work,args.source.resolve(strict=True),args.assets.resolve(strict=True))
    root=str(args.assets.resolve())
    totals=Counter()
    for i,path in enumerate(sorted(args.source.resolve().glob("*/scene.pkg")),1):
        api("scene_open",input=str(path),discard=True)
        before=api("scene_status")
        view=api("scene_projection",root=root)
        catalog=api("asset_list",root=root)
        totals.update(catalog["resolutionCounts"])
        totals.update({"audioBars":catalog["counts"]["audioBars"],"parseErrors":catalog["parseErrors"]})
        require(not view["scriptsExecuted"],"script executed")
        totals.update({"scenes":1,"resolved":len(view["resolvedOrigins"]),"runtimeOrigins":len(view["runtimeOrigins"])})
        for camera in view["cameras"]:
            totals.update({"camera."+camera["pathState"]:1})
        result=api("scene_preview",root=root,projectDefaults=True,metadataOnly=True,maxEdge=640)
        require(result["projection"]==view and result["failed"]==0,"projection mismatch")
        if i in (12,13):
            require({315,248}<=set(view["resolvedOrigins"]),"no-final-newline variant missed")
        if i==19:
            require({v.get("user") for v in view["unresolvedBindings"] if v["id"]==5236}>={"x9","y9"},
                    "missing controls must not become default positions")
        if i==24:
            require(4995 in view["resolvedOrigins"] and 267 in view["resolvedOrigins"],"unresolved parent")
            require("off-canvas" not in result["issueSummary"]["info"],"unexpected off-canvas")
            require(result["fontSources"]==dict(package=5,engine=3),"font resolution")
            cam=view["activeCamera"]
            info=next(c for c in view["cameras"] if c["id"]==cam)
            require(cam==1297271 and info["x"]==0 and info["y"]==0 and info["zoom"]==1 and
                    info["originControlled"] and info["zoomControlled"] and info["pathState"]=="empty",
                    "S24 camera bindings")
            api("camera_edit",id=cam,zoom=2,fail=True)
            api("camera_edit",id=cam,x=50,y=25,fail=True)
            require(api("scene_status")==before,"binding protection")
        require(api("scene_status")==before,"read-only operation changed document")
        print(f"S{i:02} resolved {len(view['resolvedOrigins'])} runtime {len(view['runtimeOrigins'])}",flush=True)

    api("scene_new",title="Camera test",width=640,height=360,background="#000000",discard=True)
    api("camera_edit",x=1,fail=True)
    api("camera_edit",zoom=0,fail=True)
    api("camera_edit",fov=180,fail=True)
    ident=api("camera_edit",x=10,y=15,zoom=1.25)["id"]
    initial=api("scene_projection")
    api("camera_edit",id=ident,x=-3,y=-10,zoom=1.5,fov=50)
    changed=api("scene_projection")
    require(initial!=changed and changed["cameras"][0]["x"]==-3,"camera edit ignored")
    api("scene_undo")
    require(api("scene_projection")==initial,"camera undo")
    api("scene_redo")
    require(api("scene_projection")==changed,"camera redo")
    api("project_export",output="camera",preview=False)
    api("scene_open",input="camera",discard=True)
    require(api("scene_projection")==changed,"camera round trip")
    require(totals["scenes"]==31 and totals["camera.empty"]==11 and totals["resolved"]==250, "sample drift")
    return dict(totals)


def driven_camera(api,source,script):
    # Re-use only the digest-checked script, known numeric inputs and three
    # property identifiers. Do not start the workshop or execute other code.
    sample=sorted(source.glob("*/scene.pkg"))[23]
    camera=next(o for o in read_scene(sample)[0]["objects"] if o["id"]==1297271)
    props=json.loads((sample.parent/"project.json").read_text(encoding="utf-8-sig"))["general"]["properties"]
    require(camera["camera"]=="default" and camera["origin"]["script"]==script and
            camera["origin"]["scriptproperties"]==dict(x=dict(user="x3",value=.5),y=dict(user="y1",value=.5))
            and camera["zoom"]==dict(user="newproperty30",value=1),"unexpected S24 camera controls")
    inputs={k:props[k]["value"] for k in ("x3","y1","newproperty30")}
    require(inputs==dict(x3=0,y1=0,newproperty30=1),"S24 camera defaults changed")
    api("scene_new",title="Script camera",width=640,height=360,background="#000000",discard=True)
    for x,color in ((240,"#ff0000"),(400,"#00ff00")):
        ident=api("solid_create",width=24,height=24,color=color)["id"]
        api("canvas_transform",id=ident,x=x,y=180)
    api("camera_edit",x=0,y=0,zoom=1)
    api("project_export",output="driven",format="loose",preview=False)
    base=api.root/"driven"
    doc=json.loads((base/"scene.json").read_bytes())
    project=json.loads((base/"project.json").read_bytes())
    for i,(key,val) in enumerate(inputs.items()):
        project["general"]["properties"][key]=dict(type="slider",value=val,min=-1,max=2,text=key,
                                                     order=i,fraction=True,precision=4,step=.001)
    layer=doc["objects"][2]
    layer.update(origin=dict(value="70 40 500",script=script,
                             scriptproperties=camera["origin"]["scriptproperties"]),zoom=camera["zoom"])
    for name,item in (("scene",doc),("project",project)):
        (base/(name+".json")).write_text(json.dumps(item),encoding="utf-8")
    api("scene_open",input="driven",discard=True)
    view=api("scene_projection")
    require(view["resolvedOrigins"]==[3] and view["appliedCamera"],"unresolved script camera")
    basePose=play(api)
    require(basePose==[[240,180,24,24],[400,180,24,24]],"unexpected script camera projection")
    steps=[dict(op="create",name="Locked view",length=60)]+[
        dict(op="key",index=0,frame=f,x=32,y=16,zoom=1.5) for f in (0,60)]
    api("camera_path_edit",id=3,steps=steps)
    api("project_export",output="driven-packed",format="packed",preview=False)
    api("scene_open",input="driven-packed",discard=True)
    now=api("scene_get",id=3)["value"]
    require(now["origin"]==layer["origin"] and now["zoom"]==layer["zoom"],"controls overwritten")
    pathPose=play(api)
    reference=[[152,204,36,36],[392,204,36,36]]
    require(len(pathPose)==2,"missing script camera markers")
    return dict(case="S24-controlled-path",defaultMarkers=basePose,pathMarkers=pathPose,
                unboundPathMarkers=reference,agreesWithUnbound=pathPose==reference)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--player",type=Path)
    for name in ("exe","assets","source","report"):
        p.add_argument("--"+name, type=Path,required=True)
    args=p.parse_args()
    os.environ["WPE_TEST_UNATTENDED"]="1"
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    player=args.player.resolve(strict=True) if args.player else None
    source=args.source.resolve(strict=True)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and
            (not player or not report.is_relative_to(player.parent)) and not report.is_relative_to(source),"separate report required")
    if not player:
        with ExitStack() as stack:
            work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
            result=offline(args,work,stack)
        print(result,flush=True)
        report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
        return
    sample=sorted(source.glob("*/scene.pkg"))[23]
    script=next(o["origin"]["script"] for o in read_scene(sample)[0]["objects"] if o["id"]==4995)
    require(sha256(script.encode()).hexdigest()=="151da98895ccdaed35fc14326b216b91b87afa7cd94c8a8dbfe12dec297667fd",
            "Unknown position script, refusing to execute")
    results=[]
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api=Session(stack,args.exe.resolve(strict=True),player,args.assets.resolve(strict=True),work/"camera",False)
        for zoom, x in ((0,0),(1,0),(1.5,0),(1.5,20),(-1.25,-12)):
            fixture(api,script,zoom,x)
            api("scene_preview",projectDefaults=True,maxEdge=640,output="projection.png")
            with Image.open(api.root/"projection.png") as image:
                projected=measure(image.convert("RGB"))
            (api.root/"projection.png").unlink()
            native=play(api)
            require(len(projected)==len(native)==2,"missing marker")
            error=max(abs(a-b) for left,right in zip(projected,native) for a,b in zip(left,right))
            row=dict(zoom=abs(zoom),created=zoom<0,x=x,markers=native,projected=projected,maxError=error)
            require(error<=1.0,f"marker mismatch {row}")
            print(row,flush=True)
            results.append(row)
        controlled=driven_camera(api,source,script)
        print(controlled,flush=True)
        results.append(controlled)
    report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
