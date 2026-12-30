"""Shared media, undoable dependency restoration and native replacement isolation."""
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
from verify_videos import make_clip, check_stream


def create(api,folders):
    api("scene_new",title="Source",width=640,height=360,background="#000000",discard=True)
    api("project_export",format="loose",output="input",preview=False)
    for folder in folders:
        f=folder/"input/scene.json"
        scene=json.loads(f.read_bytes())
        scene["objects"]=[dict(id=i,name=f"Object {i}",origin=f"{x} 180 0",image="models/wpe_shared.json",
                               size="96 96",custom=dict(keep=[i,1,2])) for i,x in ((1,160),(2,480))]
        f.write_text(json.dumps(scene),encoding="utf-8")
        Image.new("RGB",(96,96),"#e01820").save(folder/"red.png")
        Image.new("RGB",(96,96),"#1224ee").save(folder/"blue.png")
        (folder/"model.json").write_text('{"material":"materials/wpe_shared.json","autosize":true}',encoding="utf-8")
        (folder/"invalid.json").write_text('{"n":1}',encoding="utf-8")
        shader=dict(shader="genericimage4",textures=["wpe_shared"],blending="translucent",
                    cullmode="nocull",depthtest="disabled",depthwrite="disabled",combos={})
        (folder/"material.json").write_text(json.dumps(dict(passes=[shader])),encoding="utf-8")
    api("scene_open",input="input",discard=True)


def restore(api,root,negative):
    steps=[("models/wpe_shared.json","model.json"),("materials/wpe_shared.json","material.json"),
           ("materials/wpe_shared.tex","red.png")]
    for target,path in steps:
        def supply(name):
            return dict(root=root,target=target,path=name)
        before=api("scene_get")["value"]
        expected=api("asset_check",root=root,id=1)["missingAssets"]
        require(len(expected)==1 and expected[0]["layers"]==[1,2] and expected[0]["restorable"]
                and expected[0]["path"]==target,"indirect owners")
        if negative:
            require(not api("asset_check")["missingAssets"][0]["restorable"],"unchecked library")
            state=api("scene_status")
            api("asset_restore",**supply("invalid.json"),fail=True)
            api("asset_restore",**{**supply(path),"target":"../invalid.tex"},fail=True)
            require(api("scene_status")==state,"failed repair changed state")
            api("layer_lock",id=2,locked=True)
            gap=api("asset_check",id=1,root=root)["missingAssets"][0]
            require(gap["locked"]==[2] and not gap["restorable"],"shared lock")
            api("asset_restore",**supply(path),fail=True)
            api("scene_undo")
        api("asset_restore",**supply(path))
        if negative:
            api("asset_restore",**supply(path),fail=True)
            api("scene_undo")
            require(api("asset_check",root=root)["missingAssets"]==expected,"repair undo")
            api("scene_redo")
        require(api("scene_get")["value"]==before,"resource-only action rewrote layer")
    require(api("asset_check",root=root)["missingAssets"]==[],"remaining gaps")


def replace_only(api):
    left=api("scene_get",id=1)["value"]
    right=api("scene_get",id=2)["value"]
    swapped=api("media_replace",path="blue.png",id=1)
    require(swapped["media"]=="image" and swapped["previousModel"]==left["image"],"wrong prior model")
    require(api("scene_get",id=1)["value"]=={**left,"image":swapped["model"]},"changed image metadata")
    require(api("scene_get",id=2)["value"]==right,"second layer mutated")
    api("scene_undo")
    require(api("scene_get",id=1)["value"]==left,"replace undo")
    api("scene_redo")
    api("project_export",output="result",preview=False)
    api("scene_open",input="result",discard=True)
    api("scene_preview",output="view.png")


def verify_small(args):
    with ExitStack() as st:
        work=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,work,args.source,args.assets,work)
        folders=[api.cli_root,api.mcp_root]
        create(api,folders)
        restore(api,str(args.assets),True)
        replace_only(api)
        identical(api.cli_root/"view.png",api.mcp_root/"view.png")
        with Image.open(api.cli_root/"view.png") as im:
            require(im.getpixel((160,180))[:3]==(18,36,238) and im.getpixel((480,180))[:3]==(224,24,32),
                    "static replacement was not isolated")
        api("layer_lock",id=1,locked=True)
        api("media_replace",id=1,path="red.png",fail=True)
        api("scene_undo")
        api("media_replace",id=1,path="invalid.json",fail=True)
        movie=make_clip(args.exe,work)
        api("effect_add",id=1,name="tint",root=str(args.assets),parameters={"alpha":.5})
        api("canvas_transform",id=1,x=150,y=100,rotation=21,scaleX=.4,scaleY=.3)
        before=api("scene_get",id=1)["value"]
        api("rig_create",id=1,recipe={"bones":[{"x":0,"y":0}]})
        rig=api("rig_get",id=1)
        api("media_replace",id=1,path=str(movie),fail=True)
        require(api("rig_get",id=1)==rig,"rejected video removed mesh")
        api("scene_undo")
        require(api("scene_get",id=1)["value"]==before,"rejected video changed history")
        clip=api("media_replace",id=1,path=str(movie))
        require(api("scene_get",id=1)["value"]=={**before,"image":clip["model"],"size":"640 360"},"video metadata loss")
        api("scene_save",output="video.pkg")
        check_stream(movie,api.cli_root/"video.pkg",clip)
        identical(api.cli_root/"video.pkg",api.mcp_root/"video.pkg")
        api("scene_open",input="video.pkg")
        m=api("layer_preview",id=1,timeMs=600,maxEdge=128,metadataOnly=True)
        require(m["codec"]=="MP4","movie not playable")
        api("media_replace",id=1,path="blue.png")
        api("scene_undo")
        require(api("layer_preview",id=1,timeMs=600,maxEdge=128,metadataOnly=True)==m,"stale video cache")
        # A missing shared reference may already use the name we would generate.
        for folder in folders:
            f=folder/"input/scene.json"
            scene=json.loads(f.read_bytes())
            for o in scene["objects"]:
                o["image"]="models/wpe_image_1.json"
            f.write_text(json.dumps(scene),encoding="utf-8")
        api("scene_open",input="input",discard=True)
        api("layer_lock",id=2,locked=True)
        a=api("media_replace",id=1,path="blue.png")
        require(a["model"]!="models/wpe_image_1.json","private model reused a missing name")
        gap=api("asset_check",root=str(args.assets))["missingAssets"]
        require(len(gap)==1 and gap[0]["layers"]==[2] and gap[0]["locked"]==[2],"implicit repair")
        api("scene_undo")
        require(api("asset_check",root=str(args.assets))["missingAssets"][0]["layers"]==[1,2],"collision undo")
        print("Small replacement checks passed",flush=True)


def offline(args):
    verify_small(args)
    counts=Counter()
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"Scene sample count")
    with ExitStack() as st:
        work=Path(st.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(st,args.exe,work,args.source,args.assets)
        for folder in (api.cli_root,api.mcp_root):
            Image.new("RGB",(78,46),"#1224ee").save(folder/"mark.png")
        for i,path in enumerate(paths,1):
            api("scene_open",input=str(path),discard=True)
            report=api("asset_check",root=str(args.assets))
            require(not report["missingAssets"] and not report["parseErrors"],"unexpected unresolved dependency")
            counts.update(report["resolutionCounts"])
            eligible=None
            for o in read_scene(path)[0]["objects"]:
                model=o.get("image")
                if (isinstance(model,str) and not model.startswith("models/util/") and
                        not isinstance(o.get("size"),dict) and not api("canvas_state",id=o["id"])["locked"]):
                    eligible=o["id"]
                    break
            if eligible is None:
                eligible=api("image_import",path="mark.png")["id"]
                counts.update({"createdToReplace":1})
            old=api("scene_get",id=eligible)["value"]
            result=api("media_replace",id=eligible,path="mark.png")
            new={**old,"image":result["model"]}
            if not result.get("preservedRig"):
                new["size"]="78 46"
            require(api("scene_get",id=eligible)["value"]==new,"layer data changed")
            api("scene_undo")
            require(api("scene_get",id=eligible)["value"]==old,"source undo failed")
            api("scene_redo")
            api("scene_save",output="result.pkg")
            a,b=api.cli_root/"result.pkg",api.mcp_root/"result.pkg"
            identical(a,b)
            counts.update({"preserved":compare(path,a),"scenes":1})
            api("scene_open",input="result.pkg")
            require(api("scene_get",id=eligible)["value"]==new,"round trip")
            view=api("layer_preview",id=eligible,metadataOnly=True)
            require((view["width"],view["height"])==(78,46),"wrong decoded replacement")
            api("scene_new",title="Next",width=100,height=100,background="#000000")
            a.unlink()
            b.unlink()
            print(f"S{i:02} isolated",flush=True)
    return dict(counts)


def native(args):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    rows=[]
    for mcp in (False,True):
        with ExitStack() as st:
            work=Path(st.enter_context(tempfile.TemporaryDirectory()))
            api=Session(st,args.exe,args.player,args.assets,work/"session",mcp)
            create(api,[api.root])
            restore(api,str(args.assets),False)
            replace_only(api)
            try:
                api("native_start",width=640,height=360)
                end=time.monotonic()+8
                good=0
                while time.monotonic()<end and good<3:
                    im=capture(api).convert("RGB")
                    left=im.getpixel((160,180))
                    right=im.getpixel((480,180))
                    outside=im.getpixel((320,180))
                    good=good+1 if (left==(18,36,238) and right==(224,24,32) and outside==(0,0,0)) else 0
                    time.sleep(.1)
                require(good==3,f"isolated texture colors {left}, {right}, {outside}")
                rows.append(dict(mcp=mcp,frames=good,left=left,right=right,outside=outside))
            finally: api("native_stop")
    return rows


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","source","report","player"):
        p.add_argument("--"+key,type=Path,required=key not in ("source","player"))
    args=p.parse_args()
    if os.name=="nt": ctypes.windll.kernel32.SetErrorMode(0x8003)
    args.exe=args.exe.resolve(strict=True)
    args.assets=args.assets.resolve(strict=True)
    if args.source: args.source=args.source.resolve(strict=True)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and not report.is_relative_to(args.assets.parent)
            and (not args.source or not report.is_relative_to(args.source)),"choose independent report")
    if args.player: result=native(args)
    else:
        require(args.source,"supply source or player")
        result=offline(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(result)


if __name__=="__main__":
    main()
