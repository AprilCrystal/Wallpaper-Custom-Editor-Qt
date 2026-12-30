"""Text, fill and composition layer regression. Native checks use synthetic projects only."""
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
from PIL import Image
from verify_canvas import Pair, identical, read_scene, require
from verify_component_pixels import capture
from verify_live import Session
from verify_masks import compare

MONO="fonts/RobotoMono-Regular.ttf"


def get(api,layer):
    return api("scene_get",id=layer)["value"]


def plain(v):
    return v.get("value") if isinstance(v,dict) else v


def blank(api):
    api("scene_new",title="Title",width=640,height=360,background="#000000",discard=True)


def small(api,root):
    blank(api)
    fonts=api("font_list",root=root)["fonts"]
    require(any(f["font"]==MONO and f["source"]=="engine" for f in fonts),"no engine font")
    before=api("scene_status")
    for args in (dict(font="fonts/../file.ttf"),dict(font="systemfont_unknown"),
                 dict(opaqueBackground="true"),dict(text="x"*65537),dict(pointSize=0),
                 dict(pointSize=768,text="W"*500),dict(maxRows=0),dict(vertical="sideways"),
                 dict(maxWidth=0),dict(letterSpacing=-1025),dict(font=MONO,fontPath=str(Path(root)/MONO))):
        api("text_create",root=root,**{"text":"Title",**args},fail=True)
    for args in (dict(width=0),dict(height=-1),dict(width=8192,height=8192),dict(color="white")):
        api("solid_create",**args,fail=True)
    require(api("scene_status")==before,"negative requests mutated state")
    for folder in (api.cli_root,api.mcp_root):
        (folder/"invalid.ttf").write_bytes(b'\0\1\0\0'+b'\0'*44)
    api("text_create",text="Title",fontPath="invalid.ttf",fail=True)
    # Private ephemeral copy. No font or image is included in the report.
    item=api("text_create",text="WPE",fontPath=str(Path(root)/MONO),pointSize=12,
             horizontal="left",vertical="top",paddingX=4,paddingY=4)
    require(item["font"].startswith("fonts/wpe_") and item["layout"]["fontSource"]=="package","font not embedded")
    oid=item["id"]
    obj=get(api,oid)
    names=api("font_list")["fonts"]
    require(sum(f["source"]=="package" for f in names)==1,"embedded font count")
    require(api("scene_undo")["objects"]==0 and api("font_list")["fonts"]!=names,"font undo")
    api("scene_redo")
    require(get(api,oid)==obj and api("font_list")["fonts"]==names,"font redo")
    snapshot=api("scene_status")
    require(not api("text_style",id=oid,pointSize=12)["changed"] and api("scene_status")==snapshot,"no-op pushed")
    measure=api("text_style",id=oid,text="WPE TEST\nWPE",limitWidth=True,maxWidth=104,
                letterSpacing=1,lineSpacing=5,limitRows=True,maxRows=2,ellipsis=True,
                opaqueBackground=True,backgroundColor="#001020")["layout"]
    require(measure["truncated"] and measure["rows"]==2 and measure["left"]==-4 and measure["top"]==-4,"alignment or wrap")
    api("layer_lock",id=oid,locked=True)
    api("text_style",id=oid,text="locked",fail=True)
    api("scene_undo")
    api("text_style",id=oid,text="WPE",fontPath=str(Path(root)/MONO))
    require(api("font_list")["fonts"]==names,"duplicate font")
    api("effect_add",id=oid,name="tint",root=root)
    require(api("effect_stack",id=oid)["text"],"text effect unavailable")
    previous=get(api,oid)
    api("text_style",id=oid,opacity=.8)
    require(get(api,oid)=={**previous,"alpha":.8},"style rewrote another field")
    api("project_export",output="loose",format="loose",preview=False)
    api("scene_open",input="loose/project.json",discard=True)
    require(api("layer_preview",id=oid,metadataOnly=True)["fontSource"]=="package","reopened font")
    api("scene_save",output="repacked.pkg")
    identical(api.cli_root/"repacked.pkg",api.mcp_root/"repacked.pkg")
    api("scene_open",input="repacked.pkg")
    require(get(api,oid)=={**previous,"alpha":.8},"round trip changed style")
    # Use custom script/default wrappers to exercise numeric legacy padding
    # and unknown data. Do not execute the fixture in the player.
    for folder in (api.cli_root,api.mcp_root):
        target=folder/"loose/scene.json"
        scene=json.loads(target.read_bytes())
        obj=scene["objects"][0]
        obj["padding"]=8
        obj["custom"]={"keep":[1,2,3]}
        for key in ("pointsize","text","color","size"):
            obj[key]=dict(value=obj[key],script="export function update(v) { return v; }",
                          user="demo",custom=[4,5])
        target.write_text(json.dumps(scene),encoding="utf8")
    api("scene_open",input="loose")
    before=get(api,oid)
    api("text_style",id=oid,paddingX=12,fail=True)
    api("text_style",id=oid,paddingX=10,paddingY=10,text="Next",pointSize=18,color="#00ff00")
    after=get(api,oid)
    require(after["size"]==before["size"] and after["padding"]==10 and after["custom"]==before["custom"],"preserve bindings")
    for k in ("pointsize","text","color"):
        require(after[k]=={**before[k],"value":after[k]["value"]} and after[k]!=before[k],"changed wrapper "+k)
    api("scene_undo")
    require(before==get(api,oid),"style undo")
    api("scene_redo")
    require(after==get(api,oid),"style redo")
    return dict(engineFonts=sum(f["source"]=="engine" for f in fonts),wrapperTests=4)


def offline(args):
    packages=sorted(args.source.glob("*/scene.pkg"))
    require(len(packages)==31,"Scene sample count")
    total=Counter()
    with ExitStack() as st:
        work=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,work,args.source,args.assets)
        root=str(args.assets)
        total.update(small(api,root))
        print("Design fixtures OK",flush=True)
        for i,path in enumerate(packages,1):
            api("scene_open",input=str(path),discard=True)
            original=read_scene(path)[0]["objects"]
            fonts=api("font_list",root=root)["fonts"]
            total.update({"fontEntries":len(fonts)})
            eligible=None
            layers=[o for o in original if "text" in o]
            for obj in layers:
                oid=obj["id"]
                m=api("layer_preview",id=oid,root=root,metadataOnly=True,maxEdge=240)
                require(m["codec"]=="text" and m["width"]>0 and m["height"]>0,"missing text raster")
                total.update({"texts":1,"font."+m["fontSource"]:1,"glyphFallback":int(m["missingGlyphCount"]>0)})
                if i==24 and oid==1293:
                    require(m["fontSource"]=="engine" and "U+FF1A" in m["missingGlyphs"],"S24 punctuation")
                if not eligible and not api("canvas_state",id=oid)["locked"]:
                    eligible=obj
            if eligible:
                oid=eligible["id"]
                old=get(api,oid)
                pts=plain(old["pointsize"])
                api("text_style",id=oid,pointSize=pts+.25,root=root)
                modified=get(api,oid)
                require(modified["text"]==old["text"] and modified.get("effects")==old.get("effects"),"sample script or effect")
                api("scene_undo")
                require(get(api,oid)==old,"sample undo")
                api("scene_redo")
                require(get(api,oid)==modified,"sample redo")
                total.update({"existingEdits":1})
            title=api("text_create",text="Title",font=MONO,root=root,pointSize=15)
            fill=api("solid_create",color="#336699",width=128,height=64)
            comp=api("compose_create",width=80,height=36)
            api("surface_style",id=fill["id"],opacity=.5,height=48)
            api("surface_style",id=comp["id"],width=96)
            api("scene_undo")
            require(get(api,comp["id"])["size"]=="80 36","surface undo")
            api("scene_redo")
            api("scene_save",output="copy.pkg")
            a,b=api.cli_root/"copy.pkg",api.mcp_root/"copy.pkg"
            identical(a,b)
            total.update({"preserved":compare(path,a)})
            api("scene_open",input="copy.pkg")
            require(get(api,comp["id"])["size"]=="96 36" and get(api,fill["id"])["alpha"]==.5,"surface round trip")
            require(get(api,title["id"])["text"]=="Title","new text missing")
            if eligible: require(get(api,oid)==modified,"changed existing layer")
            api("scene_new",title="Reset",width=64,height=64,background="#000000",discard=True)
            a.unlink()
            b.unlink()
            total.update({"scenes":1})
            print(f"S{i:02} text layers {len(layers)}",flush=True)
    return dict(total)


def native_fixture(api,root,ha,va):
    blank(api)
    fill=api("solid_create",name="Fill",width=240,height=112,color="#404040")["id"]
    api("canvas_transform",id=fill,x=160,y=90)
    comp=api("compose_create",name="Compose",width=100,height=64)["id"]
    api("canvas_transform",id=comp,x=160,y=90)
    api("effect_add",id=comp,name="tint",root=root)
    text=api("text_create",name="Title",text="WPE",pointSize=12,font=MONO,root=root,
             paddingX=4,paddingY=4,opaqueBackground=True,backgroundColor="#202020",horizontal=ha,vertical=va)
    api("canvas_transform",id=text["id"],x=320,y=270)
    api("project_export",output="export",preview=False)
    api("scene_open",input="export/project.json",discard=True)
    api("scene_preview",output="static.png",root=root)
    with Image.open(api.root/"static.png") as im:
        im.load()
        return im.convert("RGB")


def measure(image):
    band=image.crop((0,0,640,180)).getchannel("R")
    masks=[band.point(lambda x:255 if x>threshold else 0).getbbox() for threshold in (15,180)]
    return masks


def native(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    rows=[]
    with ExitStack() as st:
        work=Path(st.enter_context(tempfile.TemporaryDirectory()))
        for i,(ha,va) in enumerate((("center","center"),("left","top"),("right","bottom"))):
            for mcp in (False,True):
                api=Session(st,args.exe,args.player,args.assets,work/f"run-{i}-{mcp}",mcp)
                static=native_fixture(api,str(args.assets),ha,va)
                expected=measure(static)
                try:
                    api("native_start",width=640,height=360)
                    end=time.monotonic()+8
                    good=0
                    last=None
                    while time.monotonic()<end and good<3:
                        im=capture(api).convert("RGB")
                        require(im.size==(640,360),"unexpected native resolution")
                        data=measure(im)
                        red,green,blue=im.split()
                        # The bottom twelve rows include the outside of the rounded
                        # WGC client corners, 22 px below the target.
                        solid=red.crop((0,180,320,348)).point(lambda x:255 if x>38 else 0).getbbox()
                        tint=green.crop((40,214,280,326)).point(lambda x:255 if x<12 else 0).getbbox()
                        if (all(data) and solid==(40,34,280,146) and tint==(70,24,170,88)
                                and im.getpixel((160,270))==(64,0,0) and im.getpixel((60,270))==(64,64,64)):
                            good=good+1 if data==last else 1
                            last=data
                        else:
                            good=0
                        time.sleep(.09)
                    require(good==3,f"unstable native markers {solid}, {tint}, {data}")
                    errors=[max(abs(x-y) for x,y in zip(a,b)) for a,b in zip(data,expected)]
                    print(ha,va,mcp,data,expected,errors,flush=True)
                    require(max(errors)<=5,"text layout exceeds measured tolerance")
                    rows.append(dict(horizontal=ha,vertical=va,mcp=mcp,native=data,static=expected,
                                     edgeErrors=errors,solid=solid,tint=tint,frames=good))
                finally:
                    api("native_stop")
    return rows


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","report","source","player"):
        p.add_argument("--"+key,type=Path,required=key not in ("source","player"))
    args=p.parse_args()
    if os.name=="nt": ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe=args.exe.resolve(strict=True)
    args.assets=args.assets.resolve(strict=True)
    if args.source: args.source=args.source.resolve(strict=True)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink()
            and not report.is_relative_to(args.assets.parent)
            and (not args.source or not report.is_relative_to(args.source)),"choose independent report")
    if args.player: result=native(args)
    else:
        require(args.source,"supply source or player")
        result=offline(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    if not args.player: print(result)


if __name__=="__main__":
    main()
