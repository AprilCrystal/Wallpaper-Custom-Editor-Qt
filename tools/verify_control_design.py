"""Compare control definitions, conditions and native bindings without changing source projects."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import tempfile
import time
from verify_live import Session, require, digest
from verify_canvas import Pair
from verify_component_pixels import capture
from PIL import Image


def add(key,kind,title,value=None,**fields):
    spec=dict(type=kind,text=title,**fields)
    if value is not None:
        spec["value"]=value
    return dict(op="add",key=key,definition=spec)


def changes():
    return [add("wpesection","group","Test section"),
            add("wpeshow","bool","Show marker",True),
            add("wpemode","combo","Display","on",condition="wpeshow.value",
                options=[dict(label="On",value="on"),dict(label="Off",value="off")]),
            add("wpeopacity","slider","Opacity",.5,min=0,max=1,step=.01,precision=2,
                condition='wpeshow.value && wpemode.value == "on"'),
            add("wpetint","color","Tint","0.2 0.4 0.6"),
            add("wpecaption","textinput","Title","Clouds"),
            add("wpehelp","text","Example")]


def offline(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 scenes")
    totals=Counter()
    with ExitStack() as st:
        tmp=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,tmp,args.source,args.assets)
        for i,p in enumerate(paths,1):
            api("scene_open",input=str(p),discard=True)
            original=api("scene_controls")["controls"]
            index=api("property_list")
            rows=index["properties"]
            totals["scenes"]+=1
            totals["definitions"]+=len(rows)
            for row in rows:
                if row["definition"]["type"]=="group":totals["groups"]+=1
                totals[row["display"]["state"]]+=1
            tree=api("scene_tree")["nodes"]
            for obj in tree:
                targets=api("property_targets",id=obj["id"])
                require(targets["locked"]==obj["locked"],"lock mismatch")
                for t in targets["targets"]:
                    totals["targets"]+=1
                    if "user" in t:totals["userTargets"]+=1
                    if "/scriptproperties/" in t["path"]:totals["scriptInputs"]+=1
                    if "/constantshadervalues/" in t["path"]:totals["effectParameters"]+=1
            steps=changes()
            plan=api("property_plan",steps=steps)
            require(not api("scene_status")["dirty"],"trial changed document")
            state=api("property_design",steps=steps)
            require(api("property_list")==plan and state["undoCount"]==1,"different design preview")
            edited=api("scene_controls")["controls"]
            require(all(edited[k]==v for k,v in original.items()),"altered existing controls")
            require(len(edited)==len(original)+len(steps),"missing new controls")
            for flag in (False,True):
                r=api("property_condition",condition=steps[3]["definition"]["condition"],values={"wpeshow":flag})
                require(r["visible"]==flag and r["state"] in ("shown","hidden"),"incorrect condition")
            api("scene_undo")
            api("property_design",steps=steps+[steps[1]],fail=True)
            api("property_design",steps=steps+[dict(op="remove",key="wpeshow")],fail=True)
            require(api("scene_controls")["controls"]==original,"atomicity")
            api("scene_redo")
            require(api("scene_controls")["controls"]==edited,"redo changed definitions")
            output="added"+str(i)
            api("project_export",output=output,preview=False)
            api("scene_open",input=output,discard=True)
            require(api("property_list")==plan,"exported definitions changed")
            fingerprint=digest(p)
            for root in (api.cli_root,api.mcp_root):
                require(fingerprint==digest(root/output/"scene.pkg"),"definition edit rewrote scene")
            totals["preserved"]+=1
            print(f"S{i:02}: {len(rows)} properties",flush=True)
    return dict(totals)


def independent(api,assets):
    api("scene_new",title="Native binding probe",width=640,height=360,background="#000000")
    api("property_design",steps=changes())
    names=[("color","wpetint"),("alpha","wpeopacity"),("visible",dict(name="wpemode",condition="on"))]
    for i,(name,user) in enumerate(names):
        layer=api("solid_create",color="#00ff00" if i==2 else "#ffffff",width=96,height=64)["id"]
        api("canvas_transform",id=layer,x=120+200*i,y=180)
        before=api("scene_get",id=layer)["value"]
        api("property_bind",id=layer,path="/"+name,user=user)
        api("scene_undo")
        require(before==api("scene_get",id=layer)["value"],"binding changed saved layer after undo")
        api("scene_redo")
    # A second gray patch is driven by the actual engine opacity pass.
    Image.new("RGB",(96,64),"white").save(api.root/"patch.png")
    fx=api("image_import",path="patch.png")["id"]
    api("canvas_transform",id=fx,x=320,y=72)
    api("effect_add",id=fx,root=str(assets),name="opacity",parameters=dict(alpha=.8))
    path="/effects/0/passes/0/constantshadervalues/alpha"
    api("property_bind",id=fx,path=path,user="wpeopacity")
    api("property_bind",id=fx,path="/effects/0/visible",user="wpeshow")
    api("project_export",output="packed",preview=False)
    api("scene_open",input="packed",discard=True)
    require(api("scene_get",id=fx,path=path)["value"]=={"value":.8,"user":"wpeopacity"},"pass binding lost")


def live(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    results=[]
    for mcp in (False,True):
        with ExitStack() as st:
            tmp=Path(st.enter_context(tempfile.TemporaryDirectory()))
            api=Session(st,args.exe,args.player,args.assets,tmp/"preview",mcp)
            independent(api,args.assets)
            def verify(expected):
                colors=[]
                start=time.monotonic()
                while len(colors)<3:
                    im=capture(api)
                    points=[im.getpixel((x,180)) for x in (120,320,520)]+[im.getpixel((320,288))]
                    if all(max(abs(a-b) for a,b in zip(p,q))<=1 for p,q in zip(points,expected)):
                        colors.append(points)
                    else:colors.clear()
                    require(time.monotonic()-start<6,f"unexpected samples {points}")
                return colors
            try:
                name=api("native_start",width=640,height=360)["windowName"]
                original=verify([(51,102,153),(128,128,128),(0,255,0),(128,128,128)])
                out=api("property_values",values=dict(wpetint="1 0 0",wpeopacity=.25))
                require(out["preview"]=="dispatched","compatible properties should update live")
                updated=verify([(255,0,0),(64,64,64),(0,255,0),(64,64,64)])
                require(api("native_status")["windowName"]==name,"unexpected restart")
            finally:api("native_stop")
            api("property_values",values=dict(wpemode="off",wpeshow=False))
            api("project_export",output="hidden",preview=False)
            api("scene_open",input="hidden",discard=True)
            try:
                api("native_start",width=640,height=360)
                combo=verify([(255,0,0),(64,64,64),(0,0,0),(255,255,255)])
            finally:api("native_stop")
            results.append(dict(mcp=mcp,original=original,live=updated,hidden=combo))
    return results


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
