"""Offline candidate enumeration and opt-in live tests on original patterned squares, never on the user's desktop."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import tempfile
import time
from collections import Counter
from PIL import Image,ImageDraw
from verify_live import Session,require
from verify_canvas import Pair
from verify_interaction import aligned
from verify_component_pixels import capture


def art(path):
    image=Image.new("RGB",(120,88))
    dr=ImageDraw.Draw(image)
    for r in range(11):
        for c in range(15):
            dr.rectangle((c*8,r*8,c*8+7,r*8+7),fill=(45+(r*29+c*33)%200,45+(r*15+c*13)%200,45+(r*83+c*11)%200))
    image.save(path)


def make(api,source,case):
    art(api.root/"marker.png")
    api("scene_new",title="Position",width=640,height=360,background="#000000",discard=True)
    api("image_import",path="marker.png")
    api("solid_create",width=36,height=120,color="#FF0000")
    api("project_export",format="loose",output=source,preview=False)
    f=api.root/source/"scene.json"
    scene=json.loads(f.read_bytes())
    layer,cover=scene["objects"]
    cx,cy=(18,180) if case=="edge" else (404,180)
    angle=.32 if case in ("affine","parent","occluded") else 0
    step=dict(value="164 180 0",script=f"export function update(v) {{v.x={cx};v.y={cy};return v;}}")
    layer.update(origin=step,angles=f"0 0 {angle}",scale=("1.25 0.90 1" if angle else "1 1 1"))
    if case=="parent":
        layer.update(parent=73,origin="0 0 0")
        scene["objects"].insert(0,dict(id=73,name="Parent",solid=True,disablepropagation=False,origin=step))
    cover.update(origin="404 180 0",visible=case=="occluded")
    f.write_text(json.dumps(scene),encoding="utf8")
    api("scene_open",input=source,discard=True)
    return layer["id"],cover["id"],cx,cy


def run(api,source,case):
    target,block,x,y=make(api,source,case)
    click=x+(32 if case=="occluded" else 0)
    record={"case":case}
    try:
        api("native_start",interactive=True,width=640,height=360)
        aligned(api,1)
        api("native_mode",mode="edit")
        deadline=time.monotonic()+6
        while time.monotonic()<deadline:
            im=capture(api)
            if min(im.getpixel((click,y)))>12:break
        require(min(im.getpixel((click,y)))>12,"marker absent")
        require(max(im.getpixel((164,180)))<10,"old marker still visible")
        hit=api("native_pick",x=click,y=y)
        record.update(id=hit.get("id"),source=hit["source"],dx=hit["dx"],dy=hit["dy"])
        require(hit.get("id")==target and hit["source"]=="frame",f"wrong selection {record}")
        require(abs(hit["dx"]-(x-164))<=3 and abs(hit["dy"])<=3,f"wrong tracking {record}")
        chosen=api("native_click",x=click,y=y)
        require(chosen["id"]==target and chosen["canvasX"]==164,"runtime pose became a document edit")
        if case=="occluded":
            require(im.getpixel((x,y))==(255,0,0),"no foreground")
            overlap=api("native_pick",x=x,y=y)
            require(overlap["id"]==block,"foreground not preferred")
            ids=[o["id"] for o in overlap["candidates"]]
            require(target in ids and block in ids,"lost occluded alternative")
            chosen=api("native_click",x=x,y=y,candidate=target)
            require(chosen["id"]==target,"explicit candidate ignored")
            record["overlap"]=ids
        require(not api("scene_status")["dirty"],"changed the document")
    finally:
        api("native_stop")
    return record


def authored_image(api,folder,case):
    """Generated textures and scripts only. No script is read from a package."""
    art(api.root/"test.png")
    api("scene_new",title="Live transform",width=640,height=360,background="#000000",discard=True)
    api("image_import",path="test.png")
    api("solid_create",width=190 if case=="hidden" else 80,height=150,color="#ff0000")
    api("project_export",format="loose",output=folder,preview=False)
    path=api.root/folder/"scene.json"
    doc=json.loads(path.read_bytes())
    layer,front=doc["objects"]
    front.update(origin="404 180 0",visible=case in ("blocked","hidden"))
    def control(original,script):
        return dict(value=original,script="export function update(v) {"+script+"return v;}")
    layer["origin"]=control("164 180 0","v.x=404; v.y=180;")
    if case=="pulse":
        layer["origin"]["script"]=(
            "let t=0; export function update(v) {t+=engine.frametime;"
            "v.x=Math.floor(t/1.3)%2==0?404:500; v.y=180; return v;}")
    if case in ("rotated","mirrored","resized"):
        layer["scale"]=control("1 1 1","v.x="+("-1.25" if case=="mirrored" else "1.25")+"; v.y=0.8;")
    if case in ("rotated","mirrored"):
        layer["angles"]=control("0 0 0","v.z=23;")
    if case=="camera":
        doc["objects"].append(dict(id=51,name="Camera",camera="default",zoom=1.5,
                                   origin="0 0 500",fov=50,visible=True,solid=True))
    path.write_text(json.dumps(doc),encoding="utf-8")
    api("scene_open",input=folder,discard=True)
    return layer["id"],front["id"]


def assess(api,case):
    target,front=authored_image(api,"pose-"+case,case)
    original=api("scene_get",id=target)
    rows=[]
    def check(x,y,wanted,kind,anchor=None,cover=None):
        hit=api("native_pick",x=x,y=y)
        row=dict(case=case,point=[x,y],wanted=wanted,got=hit.get("id"),source=hit["source"],test=kind,
                 limited=hit["limited"])
        row["falsePositive"]=row["got"] is not None and row["got"]!=wanted
        row["missed"]=wanted is not None and row["got"]!=wanted
        if anchor is not None and hit.get("id")==target:
            row["error"]=round(((hit["dx"]+164-anchor)**2+hit["dy"]**2)**.5,4)
            row["affine"]=hit.get("matrix")
            row["agreement"]=hit.get("agreement")
        if cover is not None:
            alt=next((o for o in hit["candidates"] if o["id"]==target and o["source"]=="frame"),None)
            row["rearMatched"]=bool(alt)
            row["rearExpected"]=cover
            if alt:
                row["masked"]=alt.get("occluded",0)
                chosen=api("native_click",x=x,y=y,candidate=target)
                require(chosen["id"]==target and chosen["canvasX"]==164,"explicit choice modified base pose")
        rows.append(row)
        return hit

    def wait_for(test):
        limit=time.monotonic()+8
        while time.monotonic()<limit:
            im=capture(api)
            if test(im):
                return im
            time.sleep(.035)
        raise AssertionError("No stable marker "+case)

    try:
        api("native_start",interactive=True,width=640,height=360)
        aligned(api,1)
        api("native_mode",mode="edit")
        x=446 if case=="camera" else 404
        if case in ("hidden","blocked"):
            im=wait_for(lambda im: im.getpixel((404,180))==(255,0,0))
            check(404,180,front,"front",cover=case=="blocked")
            if case=="blocked":
                require(min(im.getpixel((455,180)))>20,"leftovers missing")
                check(455,180,target,"visible-strip",404)
        elif case=="pulse":
            for pos in (404,500,404):
                other=500 if pos==404 else 404
                wait_for(lambda im:min(im.getpixel((pos,180)))>20 and max(im.getpixel((other,180)))<10)
                check(pos,180,target,"timed",pos)
        else:
            im=wait_for(lambda im:min(im.getpixel((x,180)))>20)
            # A bounding box alone is not sufficient. Inspect the displayed
            # footprint at several interior points and an outside location.
            bounds=im.convert("L").point(lambda v:255 if v>20 else 0).getbbox()
            require(bounds and abs((bounds[0]+bounds[2])/2-x)<2 and
                    abs((bounds[1]+bounds[3])/2-180)<2,"transformed marker moved")
            if case in ("rotated","mirrored"):
                require(bounds[3]-bounds[1]>=115,"rotation script did not produce the expected tall footprint")
            for px,py in [(x,180),(x-35,177),(x+31,186)]:
                require(min(im.getpixel((px,py)))>15,"interior probe missed")
                hit=check(px,py,target,"shape",x)
                if hit.get("id")==target:
                    choice=api("native_click",x=px,y=py)
                    require(choice["id"]==target and choice["canvasX"]==164,"document transform changed")
            rows[-1]["bounds"]=list(bounds)
            for row in rows[-3:]:
                m=row.get("affine")
                if m:
                    a,b,c,d,tx,ty=m
                    cx,cy=a*164+c*180+tx,b*164+d*180+ty
                    rx,ry=abs(a)*60+abs(c)*44,abs(b)*60+abs(d)*44
                    box=[cx-rx,cy-ry,cx+rx,cy+ry]
                    row["boxError"]=round(max(abs(a-b) for a,b in zip(box,bounds)),4)
                    row["reflection"]=(a*d-b*c)<0
        check(164,180,None,"stale")
        check(605,60,None,"outside")
        require(not api("scene_status")["dirty"] and api("scene_get",id=target)==original,"picked into scene")
    finally:
        api("native_stop")
    return rows


def matrix(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    rows=[]
    for mcp in (False,True):
        with ExitStack() as stack:
            root=Path(stack.enter_context(tempfile.TemporaryDirectory()))
            api=Session(stack,args.exe,args.player,args.assets,root/"pose",mcp)
            for case in ("blocked","hidden","rotated","resized","mirrored","camera","pulse"):
                part=assess(api,case)
                rows.extend(dict(row,mcp=mcp) for row in part)
                print("MCP" if mcp else "CLI",case,"hits",len(part),
                      "missed",sum(v["missed"] for v in part),"false",sum(v["falsePositive"] for v in part),flush=True)
    return dict(points=len(rows),missed=sum(r["missed"] for r in rows),false=sum(r["falsePositive"] for r in rows),
                coverMismatch=sum(r.get("rearMatched")!=r.get("rearExpected") for r in rows),rows=rows)


def live(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    rows=[]
    for mcp in (False,True):
        with ExitStack() as st:
            root=Path(st.enter_context(tempfile.TemporaryDirectory()))
            api=Session(st,args.exe,args.player,args.assets,root/"probe",mcp)
            for case in ("shift","affine","parent","edge","occluded"):
                row=run(api,"data"+case,case)
                row["mcp"]=mcp
                rows.append(row)
                print(row,flush=True)
    return rows


def offline(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 samples")
    counts=Counter()
    with ExitStack() as st:
        root=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,root,args.source,args.assets)
        for i,p in enumerate(paths):
            api("scene_open",input=str(p),discard=True)
            scene=api("scene_get")["value"]
            sz=scene["general"]["orthogonalprojection"]
            locked={row["id"] for row in api("scene_tree")["nodes"] if row["locked"]}
            counts["scenes"]+=1
            for a,b in [(.5,.5),(.16,.77),(.79,.36),(.5,.1)]:
                argsxy=dict(x=a*sz["width"],y=b*sz["height"])
                hit=api("canvas_hits",**argsxy)
                ids=[o["id"] for o in hit["candidates"]]
                require(not locked.intersection(ids) and len(set(ids))==len(ids),"locked/duplicate candidate")
                selected=api("canvas_select",**argsxy)
                require(selected.get("id")==hit.get("id"),"default selection disagrees")
                if len(ids)>1:counts["overlap"]+=1
                counts["points"]+=1
                counts["candidates"]+=len(ids)
            require(not api("canvas_hits",x=-1,y=-1)["candidates"],"outside hit")
            require(not api("scene_status")["dirty"],"unexpected mutation")
            if i==23:
                project=api("scene_projection",root=str(args.assets))
                layer=next(v for v in project["layers"] if v["id"]==267)
                hit=api("canvas_hits",root=str(args.assets),x=layer["x"],y=layer["y"],projectDefaults=True)
                require(any(item["id"]==267 for item in hit["candidates"]),"missed projected clock")
                counts["clock"]=1
    return dict(counts)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("assets","source","player","exe","report"):
        parser.add_argument("--"+key,type=Path,required=key not in ("source","player"))
    parser.add_argument("--matrix",action="store_true")
    parser.add_argument("--observe",action="store_true",help="Measure a baseline without the new acceptance limits")
    args=parser.parse_args()
    if os.name=="nt":ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe=args.exe.resolve(strict=True)
    require(args.player or args.source,"supply player or source")
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and not report.is_relative_to(args.assets.resolve().parent)
            and (not args.source or not report.is_relative_to(args.source.resolve())),"choose a separate report")
    require(not args.matrix or args.player,"matrix needs the selected player")
    require(not args.observe or args.matrix,"--observe only applies to matrix")
    require(not report.exists(),"use a fresh report")
    result=matrix(args) if args.matrix else live(args) if args.player else offline(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    if args.matrix:
        print({k:v for k,v in result.items() if k!="rows"})
        if not args.observe:
            require(not any(result[k] for k in ("missed","false","coverMismatch")),"incorrect selection")
            require(all(r.get("boxError",1e6)<=3.5 and r["reflection"]==(r["case"]=="mirrored")
                        for r in result["rows"] if r["test"]=="shape"),"incorrect transformed outline")
            require(all(not r["limited"] and (r["wanted"]!=1 or
                    (r["source"]=="frame" and r.get("error",1e6)<=3)) for r in result["rows"]),"unstable estimate")
    else:
        print(result)
