# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Native tests for the two- and four-pass blur templates, in one window."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile
import time
from PIL import Image

from probe_structure import index, take
from verify_component_pixels import capture
from verify_live import Session, require, read_scene


def prepare(api, assets):
    pattern=Image.new("RGB",(128,128),"black")
    pattern.paste("white",(32,32,96,96))
    pattern.save(api.root/"pattern.png")
    mask=Image.new("RGB",(128,128),"black")
    mask.paste("white",(0,0,64,128))
    mask.save(api.root/"mask.png")
    api("scene_new",title="Separable",width=640,height=320,background="#000000",discard=True)
    names=("blurprecise","blur")
    for row,name in enumerate(names):
        for col in range(5):
            ident=api("image_import",path="pattern.png",name=f"Test {row+1}.{col+1}")["id"]
            api("canvas_transform",id=ident,x=64+128*col,y=240-160*row)
            if not col:
                continue
            api("effect_add",root=str(assets),name=name,id=ident)
            info=api("effect_stack",id=ident)["effects"][0]
            passes=info["passes"]
            require(len(passes)==(2 if not row else 4) and not info.get("routeIssue"),"incomplete stack")
            steps=[{"index":0,"pass":j+row,"parameters":{"scale":("0.65 0.65" if row else "2 2") if col in (j+1,3,4) else "0.01 0.01"}}
                   for j in range(2)]
            api("effect_batch",id=ident,steps=steps)
            if col==4:
                slots=passes[-1]["masks"]
                require(len(slots)==1 and slots[0]["mode"]=="opacitymask","unexpected native mask")
                api("effect_mask",id=ident,index=0,slot=slots[0]["slot"],path="mask.png",**{"pass":len(passes)-1})
    api("project_export",output="probe",preview=False,format="packed")
    file=api.root/"probe"/"scene.pkg"
    require(len(read_scene(file)[0]["objects"])==10,"missing reference tiles")
    meta=json.loads((file.parent/"project.json").read_bytes())
    require(isinstance(meta.get("general",{}).get("properties"),dict),"missing property map")
    with file.open("rb") as f:
        _,base,entries=index(f,file.stat().st_size)
        for name in names:
            template=assets/"effects"/name
            manifest=json.loads((template/"effect.json").read_bytes())
            for key in manifest["dependencies"]+["effects/"+name+"/effect.json"]:
                loc=(template/("effect.json" if key.endswith("/effect.json") else key)).resolve()
                require(loc.is_relative_to(template.resolve()),"outside template")
                pos,size=entries[key]
                f.seek(base+pos)
                require(take(f,size)==loc.read_bytes(),"file mismatch")
    api("scene_open",input="probe/project.json",discard=True)
    state=api("asset_check",root=str(assets))
    require(not state["issues"] and not state["counts"]["missing"] and not state["counts"]["blocked"],
            "unresolved dependencies")
    return sha256(file.read_bytes()).hexdigest()


def profile(im):
    require(im.size==(640,320),"unexpected dimensions")
    px=im.load()
    result=[]
    for row in range(2):
        y=80+160*row
        cols=[]
        for col in range(5):
            x=64+128*col
            h=[px[x+d,y][0] for d in range(-60,60)]
            v=[px[x,y+d][0] for d in range(-60,60)]
            def count(a):
                return sum(5<level<250 for level in a)
            def bounds(a):
                return min(a),max(a)
            if col==0 and (bounds(h)!=(0,255) or bounds(v)!=(0,255)):
                return None
            if col==0:
                control=h
            # Even the unfiltered rectangle can have one fractional edge
            # sample per side. Compare the masked-out right edge to that
            # same-frame control, not an ideal bitmap rasterizer.
            delta=max(abs(a-b) for a,b in zip(h[72:],control[72:]))
            cols.append([count(h),count(v),count(h[:60]),count(h[60:]),h[60],delta])
        result.append(cols)
    return result


def check(rows):
    for i,row in enumerate(rows):
        ref,h,v,both,masked=row
        require(max(ref[:2])<=2 and ref[4]==255,"control not sharp")
        require(h[0]>v[0]+3 and h[1]+3<v[1],f"direction mismatch on row {i+1}")
        require(min(both[:2])>3 and abs(both[0]-both[1])<=4,f"two-axis mismatch on row {i+1}")
        require(masked[2]==both[2] and masked[2]>3 and masked[3]==ref[3] and masked[5]==0,f"mask direction mismatch on row {i+1}")


def live(api):
    seen=[]
    try:
        api("native_start",width=640,height=320)
        due=time.perf_counter()+12
        while len(seen)<12 and time.perf_counter()<due:
            row=profile(capture(api))
            if row:
                seen.append(row)
    finally:
        api("native_stop")
    require(len(seen)==12,"not enough visible frames")
    return dict(profile=seen[-1],frames=len(seen),stable=sum(item==seen[-1] for item in seen))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for field in ("assets","exe","report"):
        parser.add_argument("--"+field,type=Path,required=True)
    parser.add_argument("--player",type=Path)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    results={}
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        for mode in ("cli","mcp"):
            api=Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                        args.assets.resolve(),Path(folder)/mode,mode=="mcp")
            result=dict(sha256=prepare(api,args.assets.resolve()))
            if args.player:
                result.update(live(api))
            print(mode,result,flush=True)
            results[mode]=result
    args.report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")
    require(results["mcp"]==results["cli"],"CLI/MCP divergence")
    if args.player:
        require(results["cli"]["stable"]>=10,"unstable after loading")
        check(results["cli"]["profile"])
