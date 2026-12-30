# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Measure static and native text anchors with isolated generated charts."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile

import numpy as np
from PIL import Image
from verify_component_pixels import capture
from verify_live import Session, require

W=1024
H=1024
PRIMARY=("systemfont_arial","fonts/RobotoMono-Regular.ttf","fonts/8bitOperatorPlus8-Regular.ttf",
         "fonts/Segment7Standard.otf")
SECONDARY=("systemfont_consolas","fonts/NotoSans-Regular.ttf","fonts/Monofur-PK7og.ttf",
           "fonts/Atami-Regular.otf")
SUITES=("grid","multi","extra","tight")
ALIGN=("center","top","bottom")


def example(suite,col,row):
    """Single, multi-line, held-out faces and negative letter/line spacing."""
    font=(SECONDARY if suite=="extra" else PRIMARY)[col]
    segment="Segment7" in font
    if suite=="grid":
        return font,(8,12,20,24)[row],"17" if segment else "Hg",6,4,0,0
    if suite=="extra":
        return font,(16,18,8,9)[row],"WPE" if row<2 else "Av\nV\n19",8,5,2,(4,7,3,5)[row]
    return (font,(7,9,11,13)[row],"17\n7" if segment else "Hg\nP",10,7,
            3 if suite=="multi" else -1,6 if suite=="multi" else -4)


def draw(api,assets,align,key,suite):
    api("scene_new",title="Font chart",width=W,height=H,background="#000000",discard=True)
    items=[]
    for row in range(4):
        for col in range(4):
            f,size,label,px,py,letter,leading=example(suite,col,row)
            x=col*256+{"center":128,"top":32,"bottom":224}[align]
            y=row*256+{"center":110,"top":30,"bottom":178}[align]
            spacing={} if suite=="grid" else dict(letterSpacing=letter,lineSpacing=leading)
            horizontal={"center":"center","top":"left","bottom":"right"}[align]
            data=api("text_create",text=label,pointSize=size,root=str(assets),font=f,
                     color="#ffffff",paddingX=px,paddingY=py,opaqueBackground=True,backgroundColor="#004020",
                     vertical=align,horizontal=horizontal,**spacing)
            api("canvas_transform",id=data["id"],x=x,y=H-y)
            require(data["layout"]["fontSource"] in {"engine","installed"},"requested font not loaded")
            require(data["layout"]["rows"]==label.count("\n")+1,"line count")
            items.append(dict(col=col,row=row,x=x,y=y,align=align,label=label,font=f,
                              points=size,layout=data["layout"],suite=suite))
    before=api("scene_get",path="/objects")["value"]
    api("project_export",output=key,format="packed",preview=False)
    api("scene_open",input=key+"/project.json",discard=True)
    require(before==api("scene_get",path="/objects")["value"],"export changed text")
    m=api("asset_check",root=str(assets))["counts"]
    require(not m["blocked"] and not m["missing"],"unresolved font dependency")
    meta=api("scene_preview",output=key+".png",maxEdge=W,root=str(assets))
    require(meta["drawn"]==len(items) and not meta["failed"],"incomplete chart")
    with Image.open(api.root/(key+".png")) as im:
        require(im.size==(W,H),"wrong static size")
        frame=np.array(im.convert("RGB"))
    return items,frame


def frame(api):
    previous=None
    count=0
    try:
        api("native_start",width=W,height=H)
        for _ in range(28):
            im=capture(api)
            require(im.size==(W,H),"unexpected resolution")
            if (np.array(im)[:,:,0]>200).sum()<1000:
                count=0
                continue
            pixels=im.tobytes()
            count=count+1 if previous==pixels else 1
            previous=pixels
            if count==6:return im
    finally:
        api("native_stop")
    raise ValueError("unstable chart")


def mask(data,entry):
    l,t=entry["col"]*256,entry["row"]*256
    tile=data[t:t+256,l:l+256,:].astype(np.int16)
    def bounds(m):
        y,x=np.where(m)
        require(len(x)>0,"empty marker")
        shift=[l-entry["x"],t-entry["y"]]
        return [int(x.min()+shift[0]),int(y.min()+shift[1]),int(x.max()+1+shift[0]),int(y.max()+1+shift[1])]
    ink=tile[:,:,0]>128
    back=tile[:,:,1]>tile[:,:,2]+10
    back |= ink
    require(not (back[0].any() or back[-1].any() or back[:,0].any() or back[:,-1].any()),
            "marker crosses test-cell boundary")
    return dict(background=bounds(back),ink=bounds(ink),pixels=int(ink.sum())),ink


def compare(native,static,item):
    a,x=mask(native,item)
    b,y=mask(static,item)
    result=dict(native=a,static=b,iou=float((x&y).sum()/(x|y).sum()))
    for name in ("ink","background"):
        diff=np.array(a[name])-np.array(b[name])
        result[name+"Center"]=float(np.linalg.norm((diff[:2]+diff[2:])*.5))
        result[name+"Edge"]=int(abs(diff).max())
    return result


def stats(records):
    return {key:np.percentile([r[key] for r in records],[0,50,90,100]).round(4).tolist()
            for key in ("inkCenter","inkEdge","backgroundCenter","backgroundEdge","iou")}


def run(args):
    if os.name=="nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    result=[]
    exe,assets=args.exe.resolve(),args.assets.resolve()
    player=args.player.resolve() if args.player else None
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        sessions=[Session(stack,exe,player,assets,Path(folder)/str(flag),flag) for flag in [False,True]]
        for suite in SUITES:
            for align in ALIGN:
                key=suite+"-"+align
                items,static=draw(sessions[0],assets,align,key,suite)
                other,pixels=draw(sessions[1],assets,align,key,suite)
                require(items==other and np.array_equal(static,pixels),"CLI and MCP text mismatch")
                def package(api):
                    return sha256((api.root/key/"scene.pkg").read_bytes()).hexdigest()
                require(package(sessions[0])==package(sessions[1]),"different exports")
                record=dict(name=key,package=package(sessions[0]),static=sha256(static).hexdigest(),items=items)
                if player:
                    # Both packages are byte-identical. Use one named window
                    # at a time and alternate the command transport.
                    record["transport"]="mcp" if len(result)%2 else "cli"
                    native=np.array(frame(sessions[len(result)%2]))
                    record["native"]=sha256(native).hexdigest()
                    for item in items:
                        item.update(compare(native,static,item))
                    record["summary"]=stats(items)
                else:
                    for item in items:
                        item["static"]=mask(static,item)[0]
                print(key,record.get("summary","offline"),flush=True)
                result.append(record)
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("exe","assets","report"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--player",type=Path,help="Opt in to the selected running native player")
    args=parser.parse_args()
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.assets.resolve().parent) and
            (not args.player or not report.is_relative_to(args.player.resolve().parent)),
            "separate report required")
    rows=run(args)
    data=dict(boards=rows)
    if args.player:
        records=[e for r in rows for e in r["items"]]
        data["percentiles"]=[0,50,90,100]
        data["summary"]=stats(records)
        print("all",data["summary"])
    args.report.write_text(json.dumps(data,indent=2)+"\n",encoding="utf-8")
