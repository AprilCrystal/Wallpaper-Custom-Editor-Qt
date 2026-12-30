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
