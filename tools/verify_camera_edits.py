# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read-only source regression for camera clip authoring through CLI and MCP."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import tempfile

from probe_structure import require
from verify_canvas import Pair, identical, read_scene
from verify_particles import unchanged


def test_steps():
    return [
        dict(op="create",name="Dolly",length=90,fps=30),
        dict(op="key",index=0,frame=0,x=-30,y=-15,zoom=1),
        dict(op="key",index=0,frame=90,x=30,y=15,zoom=1.5),
        dict(op="duplicate",index=0,name="Hold"),
        dict(op="options",index=1,visible=False,mode="loop",length=180),
        dict(op="key",index=1,frame=60,x=0,interpolation="smooth"),
        dict(op="moveKey",index=1,frame=60,to=75),
        dict(op="queue",queue="sequential")]


def run(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 scene samples")
    library=args.assets.resolve()
    totals=Counter()
    steps=test_steps()
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        api=Pair(stack,args.exe.resolve(),Path(tmp),args.source.resolve(),library)
        for sample,pkg in enumerate(paths,1):
            stamp=pkg.stat()
            expected=read_scene(pkg)[0]
            objects=expected["objects"]
            cams=[i for i,layer in enumerate(objects) if "camera" in layer]
            require(len(cams)<=1,"new camera configuration requires review")
            query=dict(root=str(library))
            if cams:
                original=objects[cams[0]]
                query["id"]=original["id"]
            api("scene_open",input=str(pkg.resolve()),discard=True)
            old=api("camera_path_get",**query)
            require(old["editable"] and old["count"]==0,"unexpected initial state")
            require(old["source"]==("package" if cams else "none"),"incorrect path root")
            if cams:
                require(original==old["layer"],"camera record changed")
                totals["originScripts"]+=isinstance(original.get("origin"),dict) and "script" in original["origin"]
                totals["zoomBindings"]+=isinstance(original.get("zoom"),dict) and "user" in original["zoom"]
            checked=api("camera_path_edit",**query,steps=steps,validateOnly=True,expected=old["expected"])
            plan=api("camera_path_get",**query,steps=steps)
            require(plan["document"]==checked["document"] and plan["count"]==2,"inconsistent draft")
            point=api("camera_path_sample",**query,steps=steps,index=0,frame=22.5)
            require((point["x"],point["y"],point["zoom"])==(-15,-7.5,1.125),"draft interpolation")
            api("camera_path_edit",**query,steps=steps,expected="stale",fail=True)
            api("camera_path_edit",**query,steps=steps+[dict(op="key",index=0,frame=91,x=0)],fail=True)
            require(api("camera_path_get",**query)==old and not api("scene_status")["dirty"],"draft mutated document")
            saved=api("camera_path_edit",**query,steps=steps,expected=old["expected"])
            require(saved["created"]==(not cams) and saved["changed"] and
                    saved["document"]==checked["document"] and saved["source"]=="package","camera edit")
            owner=saved["id"]
            new_ref=saved["path"]
            changes=[]
            if cams:
                require(new_ref!=original["path"],"shared payload overwritten")
                original.update(path=new_ref,queuemode="sequential")
                require(original==saved["layer"],"camera script, binding or opaque field changed")
                changes=[("objects",cams[0],k) for k in ("path","queuemode")]
                totals["existing"]+=1
            else:
                objects.append(saved["layer"])
                totals["new"]+=1
            require(api("camera_path_sample",id=owner,index=0,frame=22.5)==point,"sample changed")
            hidden=api("camera_path_sample",id=owner,index=1,frame=75)
            require(hidden["x"]==0 and not hidden["visible"],"hidden clip lost data")
            edited=api("camera_path_get",id=owner)
            require(api("scene_status")["undoCount"]==1,"not a single edit")
            api("scene_undo")
            require(api("camera_path_get",**query)==old and not api("scene_status")["dirty"],"undo")
            api("scene_redo")
            require(api("camera_path_get",id=owner,root=str(library))==edited,"redo")
            ref=api("scene_projection",root=str(library))["cameras"][0]
            require(ref["paths"]==2 and ref["pathState"]=="native" and ref["path"]==new_ref,"projection state")
            target=f"paths-{sample:02d}.pkg"
            api("scene_save",output=target)
            a,b=api.cli_root/target,api.mcp_root/target
            identical(a,b)
            totals["preserved"]+=unchanged(pkg,a,expected,changes,{new_ref})
            api("scene_open",input=target)
            require(api("camera_path_get",id=owner)==edited,"reopened camera differs")
            api("scene_close")
            a.unlink()
            b.unlink()
            # Check a fully expanded export in each transport on one original
            # camera with bindings and on one newly inserted camera.
            if sample in (1,24):
                api("scene_open",input=str(pkg.resolve()),discard=True)
                api("camera_path_edit",**query,steps=steps)
                directory=f"loose-{sample}"
                api("project_export",output=directory,format="loose",preview=False)
                api("scene_open",input=directory,discard=True)
                require(api("camera_path_get",id=owner)==edited,"loose camera differs")
                identical(api.cli_root/directory/new_ref,api.mcp_root/directory/new_ref)
                api("scene_close")
                totals["loose"]+=1
            require((stamp.st_size,stamp.st_mtime_ns)==(pkg.stat().st_size,pkg.stat().st_mtime_ns),
                    "source changed")
            totals["scenes"]+=1
            print(f"S{sample:02d} {'existing' if cams else 'new'} camera",flush=True)
    require((totals["existing"],totals["new"],totals["preserved"])==(11,20,2800),"incomplete sample matrix")
    return dict(totals)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for flag in ("exe","assets","source","report"):
        parser.add_argument("--"+flag,type=Path,required=True)
    args=parser.parse_args()
    if os.name=="nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    report=args.report.resolve()
    require(not report.exists() and report.suffix==".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.source.resolve()) and not report.is_relative_to(args.assets.resolve().parent),
            "use a new report outside the workshop and player")
    result=run(args)
    report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(result)
