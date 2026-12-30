"""Verify atomic changes to project defaults and named-window updates, without moving the user's pointer."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import statistics
import tempfile
import time
from verify_live import Session,require,digest
from verify_canvas import Pair
from verify_component_pixels import capture


def fixture(api):
    api("scene_new",title="Test",width=640,height=360,background="#000000")
    for color in ("#ff0000","#ffffff","#00ff00","#ffffff"):
        api("solid_create",color=color,width=120,height=100)
    api("project_export",format="loose",output="saved",preview=False)
    root=api.root/"saved"
    scene=json.loads((root/"scene.json").read_bytes())
    o=scene["objects"]
    for i,obj in enumerate(o):
        obj["origin"]=str(120+200*i)+" 180 0"
    o[0]["color"]=dict(value="1 0 0",user="probeclr")
    o[1]["alpha"]=dict(value=1.0,user="probealpha")
    o[2]["visible"]=dict(value=True,user="probevis")
    o[3].update(size="12 12",origin=dict(value="28 315 0",script="var t = 0; export function update(v) { t += engine.frametime; v.x = 28 + 32 * t; return v; }"))
    (root/"scene.json").write_text(json.dumps(scene),encoding="utf8")
    pr=json.loads((root/"project.json").read_bytes())
    props=pr["general"]["properties"]
    for i,(key,kind,value) in enumerate([("probeclr","color","1 0 0"),("probealpha","slider",1.0),("probevis","bool",True)]):
        props[key]=dict(type=kind,text=key,value=value,index=i,order=i+100)
    props["probealpha"].update(min=0,max=1,step=.01,precision=2,fraction=True)
    (root/"project.json").write_text(json.dumps(pr),encoding="utf8")
    api("scene_open",input="saved",discard=True)
    api("project_export",output="packed",preview=False)
    api("scene_open",input="packed",discard=True)


def measure(im):
    rect=im.crop((0,25,640,65)).getchannel("R").point(lambda x:255 if x>130 else 0).getbbox()
    return [im.getpixel((x,180)) for x in (120,320,520)],(rect[0] if rect else None)


def live(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    results=[]
    for mcp in [False,True]:
        with ExitStack() as st:
            tmp=Path(st.enter_context(tempfile.TemporaryDirectory()))
            api=Session(st,args.exe,args.player,args.assets,tmp/"test",mcp)
            fixture(api)
            a=dict(probeclr="1 0 0",probevis=True,probealpha=1)
            b=dict(probeclr="0 0 1",probevis=False,probealpha=.25)
            origin=[(255,0,0),(255,255,255),(0,255,0)]
            changed=[(0,0,255),(64,64,64),(0,0,0)]
            steps=[("property_values",b,changed),("scene_undo",None,origin),("scene_redo",None,changed)]
            for _ in range(4):
                steps.extend([("property_values",a,origin),("property_values",b,changed)])
            try:
                token=api("native_start",width=640,height=360)["windowName"]
                start=time.monotonic()
                while True:
                    colors,x=measure(capture(api))
                    if x and x>45 and colors==origin: break
                    require(time.monotonic()-start<6,"initial positions")
                positions=[x]
                ms=[]
                for step,(name,values,expected) in enumerate(steps,1):
                    start=time.monotonic()
                    out=api(name,**({"values":values} if values else {}))
                    require(out.get("preview")=="dispatched",f"not a native update {out}")
                    while True:
                        colors,x=measure(capture(api))
                        elapsed=round((time.monotonic()-start)*1000)
                        require(x is not None and x>=positions[-1],"timer marker reset")
                        if colors==expected:
                            positions.append(x)
                            ms.append(elapsed)
                            break
                        require(elapsed<3000,f"unexpected rendered colors {colors}")
                    status=api("native_status")
                    require(status["active"] and not status["stale"] and status["windowName"]==token and
                            status["propertyUpdates"]==step,"preview restarted")
                require(positions[-1]-positions[0]>=10,"timer marker did not advance")
                results.append(dict(mcp=mcp,steps=len(steps),ms=ms,markerX=positions,medianMs=statistics.median(ms)))
            finally:api("native_stop")
    return results


def alternate(spec):
    v=spec["value"]
    t=spec["type"]
    if t=="bool":return not v
    if t=="color":return "0.1 0.5 0.9" if v!="0.1 0.5 0.9" else "1 0 0"
    if t=="slider":return spec["min"] if spec["min"]!=v else spec["max"]
    if t=="textinput":return "中文\nTest"
    if t=="combo":return next((i["value"] for i in spec["options"] if i["value"]!=v),v)
    return v


def offline(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"scene samples")
    count=Counter()
    with ExitStack() as st:
        tmp=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,tmp,args.source,args.assets)
        for i,p in enumerate(paths):
            raw=(p.parent/"project.json").read_bytes()
            controls=json.loads(raw)["general"]["properties"]
            api("scene_open",input=str(p),discard=True)
            index=api("property_list")
            require(len(index["properties"])==len(controls),"partial control list")
            before=api("scene_get")
            changes={}
            for row in index["properties"]:
                key=row["key"]
                spec=controls[key]
                require(spec==row["definition"],"missing unknown field")
                if row["editable"]:
                    v=alternate(spec)
                    if v!=spec["value"]:
                        changes[key]=v
                        count[spec["type"]]+=1
            count.update(scenes=1,properties=len(controls),editable=index["editable"],live=index["live"])
            if not changes:continue
            api("property_values",values={**changes,"missing$":True},fail=True)
            api("property_values",values={},fail=True)
            require(not api("scene_status")["dirty"],"partially applied defaults")
            status=api("property_values",values=changes)
            require(status["undoCount"]==1 and status["requiresProject"],"undo scope")
            require(not api("property_values",values=changes)["changed"],"unnecessary undo")
            require(api("scene_get")==before,"bound layer was modified")
            api("scene_save",output="partial.pkg",fail=True)
            require(not api("scene_undo")["dirty"] and api("scene_controls")["controls"]==controls,"undo lost data")
            api("scene_redo")
            expected={k:({**v,"value":changes[k]} if k in changes else v) for k,v in controls.items()}
            require(api("scene_controls")["controls"]==expected,"redo defaults")
            dest=f"scene{i}"
            api("project_export",output=dest,preview=False,markSaved=True)
            require(not api("scene_status")["dirty"],"export clean point")
            for folder in [api.cli_root,api.mcp_root]:
                require(digest(folder/dest/"scene.pkg")==digest(p),"unexpected archive change")
            api("scene_open",input=dest)
            require(api("scene_controls")["controls"]==expected and api("scene_get")==before,"reopening")
            require((p.parent/"project.json").read_bytes()==raw,"modified original")
            count["exported"]+=1
    return dict(count)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("assets","source","player","exe","report"):
        parser.add_argument("--"+key,type=Path,required=key not in ("source","player"))
    args=parser.parse_args()
    if os.name=="nt":ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe=args.exe.resolve(strict=True)
    require(args.player or args.source,"supply player or source")
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and not report.is_relative_to(args.assets.resolve().parent)
            and (not args.source or not report.is_relative_to(args.source.resolve())),"choose a separate report")
    result=live(args) if args.player else offline(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    print(result)
