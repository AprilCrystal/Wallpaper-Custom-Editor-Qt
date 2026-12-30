# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check static preview, blend fields, locks and package round trips on read-only local samples."""
import argparse
from collections import Counter
from contextlib import ExitStack
from copy import deepcopy
import ctypes
import json
import os
from pathlib import Path
import tempfile

from probe_structure import require
from verify_canvas import Pair, identical, read_scene
from verify_particles import unchanged


def check_preview(api, root, name):
    result=api("scene_preview",output=name,maxEdge=640,root=root)
    require(result["failed"]==0, "resource failure")
    require(not any(r["code"]=="blend-fallback"
                    for r in result["issues"]), "unsupported mode")
    identical(api.cli_root/name,api.mcp_root/name)
    return result


def edit(api, layer, mode):
    previous=deepcopy(layer)
    item=layer["id"]
    state=api("canvas_state",id=item)
    require(state["blendMode"]==layer.get("colorBlendMode",0), "incorrect stored mode")
    if state["locked"]:
        api("canvas_blend",id=item,mode=mode,fail=True)
        return False
    require(state["blendEditable"], "uneditable layer")
    changed=api("canvas_blend",id=item,mode=mode)
    require(changed["blendMode"]==mode, "wrong mode")
    layer["colorBlendMode"]=mode
    require(api("scene_get",id=item)["value"]==layer,"lost layer data")
    api("scene_undo")
    require(api("scene_get",id=item)["value"]==previous,"blend undo")
    api("scene_redo")
    require(api("scene_get",id=item)["value"]==layer,"blend redo")
    return True


def run(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 samples")
    total=Counter()
    modes=Counter()
    root=str(args.assets.resolve())
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        api=Pair(stack,args.exe.resolve(),Path(folder),args.source.resolve(),args.assets.resolve())
        catalog=api("canvas_blend_modes")["modes"]
        require([o["mode"] for o in catalog]==list(range(33)),"catalog mismatch")
        require([o["mode"] for o in catalog if o["ignoresOpacity"]]==[5,10],"incorrect opacity handling")
        for i,pkg in enumerate(paths,1):
            original=pkg.stat()
            doc=read_scene(pkg)[0]
            api("scene_open",input=str(pkg.resolve()),discard=True)
            before=check_preview(api,root,"base.png")
            total["drawn"]+=before["drawn"]
            edits=[]
            seen=set()
            for idx,layer in enumerate(doc["objects"]):
                old=layer.get("colorBlendMode",0)
                modes[old]+=1
                field=next((k for k in ("image","text") if k in layer),None)
                if not field:
                    continue
                total["surfaces"]+=1
                if old==0 and field in seen:
                    continue
                new=(old+1+total["changes"]%32)%33
                item=layer["id"]
                state=api("canvas_state",id=item)
                if not edits and not state["locked"]:
                    api("layer_lock",id=item,locked=True)
                    api("canvas_blend",id=item,mode=new,fail=True)
                    api("scene_undo")
                    require(api("scene_get",id=item)["value"]==layer, "lock refusal mutated layer")
                    total["locks"]+=1
                relock=bool(state["locked"] and layer.get("locktransforms") and not layer.get("parent"))
                if relock:
                    api("canvas_blend",id=item,mode=new,fail=True)
                    api("layer_lock",id=item,locked=False)
                    layer["locktransforms"]=False
                    total["explicitUnlocks"]+=1
                if edit(api,layer,new):
                    seen.add(field)
                    edits.append(("objects",idx))
                    total["changes"]+=1
                    total[field]+=1
                    total["nonzero"]+=bool(old)
                else:
                    total["locked"]+=1
                if relock:
                    api("layer_lock",id=item,locked=True)
                    layer["locktransforms"]=True
            require(edits,"expected at least one editable layer")
            name=f"test{i}.pkg"
            api("scene_save",output=name)
            a,b=api.cli_root/name,api.mcp_root/name
            identical(a,b)
            total["preservedAssets"]+=unchanged(pkg,a,doc,edits,set())
            api("scene_open",input=name)
            for _,index in edits:
                layer=doc["objects"][index]
                require(api("canvas_state",id=layer["id"])["blendMode"]==layer["colorBlendMode"], "reopen blend")
            check_preview(api,root,"new.png")
            api("scene_close")
            a.unlink()
            b.unlink()
            for folder_ in (api.cli_root,api.mcp_root):
                for png in ("base.png","new.png"):
                    (folder_/png).unlink()
            require((original.st_size,original.st_mtime_ns)==(pkg.stat().st_size,pkg.stat().st_mtime_ns),"source changed")
            total["scenes"]+=1
            print(f"S{i:02d} {len(edits)} edited layers",flush=True)
    require(total["surfaces"]==915 and total["preservedAssets"]==2800, "sample coverage")
    return {**total,"modes":dict(sorted(modes.items()))}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("exe","assets","source","report"):
        parser.add_argument("--"+k,required=True,type=Path)
    args=parser.parse_args()
    if os.name=="nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    result=run(args)
    args.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(result)
